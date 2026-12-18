#include "soc/rtc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if !CONFIG_APP_BUILD_TYPE_PURE_RAM_APP
#error RAM only
#endif

void probe(void);

void app_main(void)
{
    rtc_cpu_freq_config_t saved, xtal;
    rtc_clk_cpu_freq_get_config(&saved);
    if (!rtc_clk_cpu_freq_mhz_to_config(40, &xtal))
        return;
    portDISABLE_INTERRUPTS();
    rtc_clk_cpu_freq_set_config_fast(&xtal);
    probe();
    rtc_clk_cpu_freq_set_config_fast(&saved);
    portENABLE_INTERRUPTS();
}
