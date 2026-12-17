#include "board/keyboard.h"

#include "board/pins.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "i2c.h"
#include "key.h"

enum {
    CFG = 0x01,
    INT_STAT = 0x02,
    KEY_EVENT_A = 0x04,
    KP_GPIO_1 = 0x1d, /* Which pins belong to the matrix: rows, then columns. */
    KP_GPIO_2 = 0x1e,
};

enum {
    ADDRESS = 0x34,
    TIMEOUT_MS = 20,
    POLL_MS = 250, /* In case an interrupt is ever missed. */
};

static i2c_master_dev_handle_t chip;
static SemaphoreHandle_t pending;
static volatile bool woken;

static void IRAM_ATTR wake(void *unused)
{
    BaseType_t switch_task = pdFALSE;
    xSemaphoreGiveFromISR(pending, &switch_task);
    portYIELD_FROM_ISR(switch_task);
}

void IRAM_ATTR keyboard_wake(void)
{
    woken = true;
    wake(NULL);
}

static esp_err_t put(uint8_t reg, uint8_t value)
{
    return i2c_master_transmit(chip, (uint8_t[]){reg, value}, 2, TIMEOUT_MS);
}

/* 0 when there is nothing, and also when the chip does not answer. */
static uint8_t get(uint8_t reg)
{
    uint8_t value = 0;
    if (i2c_master_transmit_receive(chip, &reg, 1, &value, 1, TIMEOUT_MS) != ESP_OK)
        return 0;
    return value;
}

void keyboard_start(void)
{
    chip = i2c_device(ADDRESS);
    pending = xSemaphoreCreateBinary();

    const gpio_config_t line = {
        .pin_bit_mask = 1ull << PIN_KEYBOARD_EVENT,
        .mode = GPIO_MODE_INPUT,
        .intr_type = GPIO_INTR_NEGEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&line));
    ESP_ERROR_CHECK(gpio_install_isr_service(ESP_INTR_FLAG_IRAM));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_KEYBOARD_EVENT, wake, NULL));

    ESP_ERROR_CHECK(put(KP_GPIO_1, 0x7f));
    ESP_ERROR_CHECK(put(KP_GPIO_2, 0xff));
    /* Report keys, and raise the line again when events are left after the interrupt was cleared. */
    ESP_ERROR_CHECK(put(CFG, 0x11));
    while (get(KEY_EVENT_A))
        ;
    ESP_ERROR_CHECK(put(INT_STAT, 0x1f));
}

bool keyboard_next(key_event_t *event, int ms)
{
    TickType_t start = xTaskGetTickCount(), wait = pdMS_TO_TICKS(ms);
    for (;;) {
        uint8_t code = get(KEY_EVENT_A);
        if (code && key_decode(code, event))
            return true;
        if (code)
            continue;
        put(INT_STAT, 0x01);
        if (woken) {
            woken = false;
            return false;
        }
        TickType_t spent = xTaskGetTickCount() - start;
        if (spent >= wait)
            return false;
        TickType_t left = wait - spent, poll = pdMS_TO_TICKS(POLL_MS);
        xSemaphoreTake(pending, left < poll ? left : poll);
    }
}
