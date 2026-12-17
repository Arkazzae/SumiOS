#include "board/button.h"

#include "board/keyboard.h"
#include "board/pins.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_check.h"

static void IRAM_ATTR changed(void *unused)
{
    keyboard_wake();
}

void button_start(void)
{
    const gpio_config_t pin = {
        .pin_bit_mask = 1ull << PIN_BUTTON,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&pin));
    /* keyboard_start has installed the interrupt service. */
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_BUTTON, changed, NULL));
}

bool button_down(void)
{
    return !gpio_get_level(PIN_BUTTON);
}
