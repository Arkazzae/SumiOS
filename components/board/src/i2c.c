#include "i2c.h"

#include "board/pins.h"
#include "esp_check.h"

i2c_master_dev_handle_t i2c_device(uint8_t address)
{
    static i2c_master_bus_handle_t bus;
    if (!bus) {
        const i2c_master_bus_config_t config = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = PIN_I2C_DATA,
            .scl_io_num = PIN_I2C_CLOCK,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
        };
        ESP_ERROR_CHECK(i2c_new_master_bus(&config, &bus));
    }
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = 400 * 1000,
    };
    i2c_master_dev_handle_t device;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &config, &device));
    return device;
}
