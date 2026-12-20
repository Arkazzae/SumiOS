#include "board/motion.h"

#include <string.h>

#include "bmi270.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c.h"

enum { TIMEOUT_MS = 20 };
static i2c_master_dev_handle_t chip;
static bmi270_t sensor;
static bool gyro_on;

static bool write_register(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    uint8_t packet[1 + BMI270_CHUNK] = {reg};
    if (address != BMI270_ADDRESS || count > BMI270_CHUNK)
        return false;
    memcpy(packet + 1, data, count);
    return i2c_master_transmit(chip, packet, count + 1, TIMEOUT_MS) == ESP_OK;
}

static bool read_register(uint8_t address, uint8_t reg, uint8_t *out, size_t count)
{
    return address == BMI270_ADDRESS &&
           i2c_master_transmit_receive(chip, &reg, 1, out, count, TIMEOUT_MS) == ESP_OK;
}

static const bmi270_bus_t bus = {.read = read_register, .write = write_register};

bool motion_start(void)
{
    if (!chip)
        chip = i2c_device(BMI270_ADDRESS);
    sensor = (bmi270_t){0};
    int16_t sample[3];
    for (;;) {
        int delay = bmi270_step(&sensor, &bus, sample);
        if (delay < 0)
            return delay == BMI270_READY;
        if (delay)
            vTaskDelay(pdMS_TO_TICKS(delay));
    }
}

bool motion_read(int16_t out[3])
{
    return chip && bmi270_read(&bus, out);
}

bool motion_turn(int16_t out[3])
{
    if (!chip)
        return false;
    if (!gyro_on) {
        /* GYR_CONF: 100 Hz, normal filtering. GYR_RANGE: +/-2000 deg/s. */
        const uint8_t config[] = {0xe8, 0x00}, power = 6;
        if (!write_register(BMI270_ADDRESS, 0x42, config, sizeof config) ||
            !write_register(BMI270_ADDRESS, 0x7d, &power, 1))
            return false;
        gyro_on = true;
        vTaskDelay(pdMS_TO_TICKS(85));
    }
    return read_register(BMI270_ADDRESS, 0x12, (uint8_t *)out, 6);
}

void motion_stop(void)
{
    gyro_on = false;
    bmi270_stop(&sensor, &bus);
}
