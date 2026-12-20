/* The same register sequence serves the scheduled driver and the blocking
 * board API. The caller owns the time between steps and the I2C bus. */
#include "bmi270.h"

enum {
    CHIP_ID = 0x00,
    ACC_X = 0x0c,
    INTERNAL_STATUS = 0x21, /* Its low 4 bits are 1 once the program runs. */
    ACC_CONF = 0x40,
    ACC_RANGE = 0x41,
    INIT_CTRL = 0x59,
    INIT_ADDR = 0x5b, /* Two bytes: the place in the program in words, low 4 bits first. */
    INIT_DATA = 0x5e,
    PWR_CONF = 0x7c,
    PWR_CTRL = 0x7d,
    CMD = 0x7e,
};
enum { PROBE, POWER, BEGIN, LOAD, WAIT, FIRST, ACTIVE, FAILED };

static bool put(const bmi270_bus_t *bus, uint8_t reg, uint8_t value)
{
    return bus->write(BMI270_ADDRESS, reg, &value, 1);
}

bool bmi270_read(const bmi270_bus_t *bus, int16_t out[3])
{
    uint8_t raw[6];
    if (!bus->read(BMI270_ADDRESS, ACC_X, raw, sizeof raw))
        return false;
    for (int i = 0; i < 3; i++)
        out[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8);
    return true;
}

void bmi270_stop(bmi270_t *sensor, const bmi270_bus_t *bus)
{
    if (sensor->phase != PROBE && sensor->phase != FAILED) {
        put(bus, PWR_CTRL, 0x00);
        put(bus, PWR_CONF, 0x03);
    }
    *sensor = (bmi270_t){0};
}

int bmi270_step(bmi270_t *sensor, const bmi270_bus_t *bus, int16_t out[3])
{
    uint8_t value;
    switch (sensor->phase) {
    case PROBE:
        if (!bus->read(BMI270_ADDRESS, CHIP_ID, &value, 1) || value != 0x24)
            break;
        put(bus, CMD, 0xb6); /* Reset may not be acknowledged. */
        sensor->phase = POWER;
        return 4;
    case POWER:
        if (!put(bus, PWR_CONF, 0x00))
            break;
        sensor->phase = BEGIN;
        return 1;
    case BEGIN:
        if (!put(bus, INIT_CTRL, 0x00))
            break;
        sensor->phase = LOAD;
        return 0;
    case LOAD: {
        /* INIT_ADDR is in words, low nibble followed by high byte. */
        unsigned word = sensor->offset / 2;
        uint8_t place[] = {word & 15, word >> 4};
        if (!bus->write(BMI270_ADDRESS, INIT_ADDR, place, sizeof place) ||
            !bus->write(BMI270_ADDRESS, INIT_DATA, bmi270_config + sensor->offset, BMI270_CHUNK))
            break;
        sensor->offset += BMI270_CHUNK;
        if (sensor->offset < BMI270_CONFIG_SIZE)
            return 0;
        if (!put(bus, INIT_CTRL, 0x01))
            break;
        sensor->phase = WAIT;
        sensor->remaining = 30;
        return 1;
    }
    case WAIT:
        if (!bus->read(BMI270_ADDRESS, INTERNAL_STATUS, &value, 1) || (value & 15) != 1) {
            if (--sensor->remaining)
                return 1;
            break;
        }
        if (!put(bus, ACC_CONF, 0xa8) || !put(bus, ACC_RANGE, 0) || !put(bus, PWR_CTRL, 4))
            break;
        sensor->phase = FIRST;
        sensor->remaining = 100;
        return 1;
    case FIRST:
        /* The new-data flag stays clear on this board. Wait for gravity. */
        if (bmi270_read(bus, out) && (out[0] | out[1] | out[2])) {
            sensor->phase = ACTIVE;
            return BMI270_READY;
        }
        if (--sensor->remaining)
            return 1;
        break;
    case ACTIVE:
        return BMI270_READY;
    case FAILED:
        return BMI270_ERROR;
    }
    bmi270_stop(sensor, bus);
    sensor->phase = FAILED;
    return BMI270_ERROR;
}
