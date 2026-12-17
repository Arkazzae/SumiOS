#include "board/battery.h"

#include "board/pins.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_check.h"
#include "lipo.h"

enum { SAMPLES = 16, DIVIDER = 2 };

static adc_oneshot_unit_handle_t unit;
static adc_channel_t channel;
static adc_cali_handle_t calibration;
static int shown = -1;

void battery_start(void)
{
    adc_unit_t id;
    ESP_ERROR_CHECK(adc_oneshot_io_to_channel(PIN_BATTERY, &id, &channel));
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&(adc_oneshot_unit_init_cfg_t){.unit_id = id}, &unit));
    const adc_oneshot_chan_cfg_t input = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_12};
    ESP_ERROR_CHECK(adc_oneshot_config_channel(unit, channel, &input));
    const adc_cali_curve_fitting_config_t curve = {
        .unit_id = id,
        .chan = channel,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    ESP_ERROR_CHECK(adc_cali_create_scheme_curve_fitting(&curve, &calibration));
}

uint8_t battery_percent(void)
{
    int sum = 0, raw, mv = 0;
    for (int i = 0; i < SAMPLES; i++)
        if (adc_oneshot_read(unit, channel, &raw) == ESP_OK)
            sum += raw;
    adc_cali_raw_to_voltage(calibration, (sum + SAMPLES / 2) / SAMPLES, &mv);
    int percent = lipo_percent(mv * DIVIDER);
    shown = shown < 0 ? percent : lipo_steady(shown, percent);
    return (uint8_t)shown;
}
