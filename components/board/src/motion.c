#include "board/motion.h"

#include <string.h>

#include "bmi270.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2c.h"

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

enum {
    ADDRESS = 0x69,
    ID = 0x24,
    TIMEOUT_MS = 20,
    WAIT_MS = 30,   /* For the program to start. */
    FIRST_MS = 100, /* For the first reading, which took 30 to 50 ms. */
    CHUNK = 64,     /* 1.6 ms on the bus, which the keyboard shares. */
};

static i2c_master_dev_handle_t chip;

static bool put(uint8_t reg, uint8_t value)
{
    return i2c_master_transmit(chip, (uint8_t[]){reg, value}, 2, TIMEOUT_MS) == ESP_OK;
}

static bool get(uint8_t reg, uint8_t *out, size_t n)
{
    return i2c_master_transmit_receive(chip, &reg, 1, out, n, TIMEOUT_MS) == ESP_OK;
}

/* 128 writes of CHUNK bytes, 220 ms in all. */
static bool load(void)
{
    uint8_t chunk[1 + CHUNK] = {INIT_DATA};
    if (!put(INIT_CTRL, 0x00))
        return false;
    for (int at = 0; at < BMI270_CONFIG_SIZE; at += CHUNK) {
        const uint8_t place[] = {INIT_ADDR, (uint8_t)(at / 2 & 15), (uint8_t)(at / 2 >> 4)};
        memcpy(chunk + 1, bmi270_config + at, CHUNK);
        if (i2c_master_transmit(chip, place, sizeof place, TIMEOUT_MS) != ESP_OK ||
            i2c_master_transmit(chip, chunk, sizeof chunk, TIMEOUT_MS) != ESP_OK)
            return false;
    }
    return put(INIT_CTRL, 0x01);
}

/* Until the program has started, for up to WAIT_MS. */
static bool running(void)
{
    uint8_t status = 0;
    for (int ms = 0; ms < WAIT_MS && (status & 15) != 1; ms++) {
        vTaskDelay(pdMS_TO_TICKS(1));
        get(INTERNAL_STATUS, &status, 1);
    }
    return (status & 15) == 1;
}

/* From a reset to the first reading. */
static bool wake(void)
{
    put(CMD, 0xb6); /* A reset, which it may not acknowledge. */
    /* With two ticks the chip sometimes rejects the first write after reset. */
    vTaskDelay(pdMS_TO_TICKS(4));
    /* Without the power saving that slows every access down. Then 100 readings a second. */
    if (!put(PWR_CONF, 0x00))
        return false;
    vTaskDelay(pdMS_TO_TICKS(1));
    if (!load() || !running() || !put(ACC_CONF, 0xa8) || !put(ACC_RANGE, 0x00) ||
        !put(PWR_CTRL, 0x04))
        return false;
    /* Until the first reading. Its flag for new data stays 0 here, measured, but no real reading
     * is exactly 0 on all three axes. */
    int16_t a[3] = {0};
    for (int ms = 0; ms < FIRST_MS && !(a[0] | a[1] | a[2]); ms++) {
        vTaskDelay(pdMS_TO_TICKS(1));
        motion_read(a);
    }
    return a[0] | a[1] | a[2];
}

bool motion_start(void)
{
    uint8_t id = 0;
    if (!chip)
        chip = i2c_device(ADDRESS);
    if (!get(CHIP_ID, &id, 1) || id != ID)
        return false;
    if (wake())
        return true;
    motion_stop(); /* Not left half awake. */
    return false;
}

bool motion_read(int16_t out[3])
{
    uint8_t raw[6];
    if (!get(ACC_X, raw, sizeof raw))
        return false;
    for (int i = 0; i < 3; i++)
        out[i] = (int16_t)(raw[2 * i] | raw[2 * i + 1] << 8);
    return true;
}

void motion_stop(void)
{
    put(PWR_CTRL, 0x00);
    put(PWR_CONF, 0x03);
}
