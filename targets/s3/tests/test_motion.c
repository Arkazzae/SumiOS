/* Script the BMI270 registers independently of the GPIO-level I2C tests. */
#include "test.h"
#include "bmi270.h"
#include "axes.h"
#include <string.h>

static unsigned block, polls, readings, writes, stopped, disabled, fail_block;
static bool absent, never_ready, no_data;

static bool put(uint8_t address, uint8_t reg, const uint8_t *data, size_t n)
{
    CHECK_EQ(address, 0x69);
    ++writes;
    if (reg == 0x5b) {
        CHECK_EQ(n, 2);
        CHECK_EQ(data[0], 0);
        CHECK_EQ(data[1], block * 2);
        return true;
    }
    if (reg == 0x5e) {
        CHECK_EQ(n, 64);
        CHECK(block < 128 && !memcmp(data, bmi270_config + block * 64, 64));
        ++block;
        return block != fail_block;
    }
    CHECK_EQ(n, 1);
    switch (reg) {
    case 0x7e:
        CHECK_EQ(*data, 0xb6);
        CHECK_EQ(writes, 1);
        return false; /* Reset does not have to ACK. */
    case 0x7c:
        if (*data == 3)
            ++disabled;
        else
            CHECK_EQ(*data, 0);
        break;
    case 0x59:
        CHECK_EQ(*data, block == 128);
        break;
    case 0x40:
        CHECK_EQ(*data, 0xa8);
        break;
    case 0x41:
        CHECK_EQ(*data, 0);
        break;
    case 0x7d:
        if (*data == 0)
            ++stopped;
        else
            CHECK_EQ(*data, 4);
        break;
    default:
        CHECK(false);
    }
    return true;
}

static bool get(uint8_t address, uint8_t reg, uint8_t *data, size_t n)
{
    CHECK_EQ(address, 0x69);
    if (!reg) {
        CHECK_EQ(n, 1);
        *data = absent ? 0x23 : 0x24;
    } else if (reg == 0x21) {
        CHECK_EQ(block, 128);
        CHECK_EQ(n, 1);
        *data = ++polls >= 3 && !never_ready ? 0x81 : 0;
    } else {
        CHECK_EQ(reg, 0x0c);
        CHECK_EQ(n, 6);
        static const uint8_t xyz[] = {0, 0xe0, 0, 0x10, 0, 0x40};
        if (++readings < 4 || no_data)
            memset(data, 0, n);
        else
            memcpy(data, xyz, n);
    }
    return true;
}

static const bmi270_bus_t bus = {.write = put, .read = get};
static int16_t sample[3];

static void reset(void)
{
    block = polls = readings = writes = stopped = disabled = fail_block = 0;
    absent = never_ready = no_data = false;
}

static int start(bmi270_t *sensor)
{
    for (unsigned i = 0; i < 300; ++i) {
        unsigned before = block;
        int step = bmi270_step(sensor, &bus, sample);
        CHECK(block - before <= 1);
        if (step < 0)
            return step;
        CHECK_EQ(step, i == 0 ? 4 : i == 1 || block == 128 ? 1 : 0);
    }
    CHECK(false);
    return BMI270_ERROR;
}

int main(void)
{
    bmi270_t sensor = {0};
    CHECK_EQ(start(&sensor), BMI270_READY);
    CHECK_EQ(block, 128);
    CHECK_EQ(polls, 3);
    CHECK_EQ(readings, 4);
    os_tilt_t tilt = tilt_from_chip(sample);
    CHECK_EQ(tilt.x, 500);
    CHECK_EQ(tilt.y, 250);
    CHECK_EQ(tilt.z, 1000);
    bmi270_stop(&sensor, &bus);
    CHECK_EQ(stopped, 1);
    CHECK_EQ(disabled, 1);
    reset();
    absent = true;
    CHECK_EQ(start(&sensor), BMI270_ERROR);
    CHECK_EQ(writes, 0);
    bmi270_stop(&sensor, &bus);
    reset();
    for (unsigned i = 0; i < 10; ++i)
        CHECK(bmi270_step(&sensor, &bus, sample) >= 0);
    CHECK_EQ(block, 7);
    bmi270_stop(&sensor, &bus);
    CHECK_EQ(stopped, 1);
    CHECK_EQ(disabled, 1);
    for (unsigned i = 1; i <= 130; ++i) {
        reset();
        fail_block = i;
        never_ready = i == 129;
        no_data = i == 130;
        CHECK_EQ(start(&sensor), BMI270_ERROR);
        CHECK_EQ(block, i <= 128 ? i : 128);
        if (never_ready)
            CHECK_EQ(polls, 30);
        if (no_data)
            CHECK_EQ(readings, 100);
        bmi270_stop(&sensor, &bus);
        CHECK_EQ(stopped, 1);
        CHECK_EQ(disabled, 1);
    }
    TEST_END();
}
