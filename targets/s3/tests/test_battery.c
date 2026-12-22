#include "test.h"

#define S3_ADC_TEST
#include "../battery.c"

static s3_battery_t adc;

static int sample(unsigned raw, int shown)
{
    chip.raw = raw;
    for (unsigned i = 0; i <= 2 * SAMPLES; ++i) {
        int result = s3_battery_step(&adc, shown);
        if (result != S3_ADC_PENDING) {
            CHECK_EQ(adc.pending, 0);
            CHECK_EQ(chip.sar[3] & START, 0);
            return result;
        }
    }
    CHECK(0);
    return S3_NO_BATTERY;
}

static void released(void)
{
    CHECK_EQ(chip.mask, 0x400a1);
    CHECK_EQ(chip.enable, 0x1e);
    CHECK_EQ(chip.sar[15], 0x40000030);
    CHECK_EQ(chip.sar[65], 0x80000010);
    CHECK_EQ(chip.clocks, 0x00400020);
    CHECK_EQ(chip.reset, 0x10000003);
    CHECK_EQ(adc.pending, 0);
    CHECK_EQ(chip.sar[3] & (START | (0xfffu << 19)), 0);
    CHECK_EQ(chip.lost, 0);
}

int main(void)
{
    chip.mask = 0x400a1;
    chip.enable = 0x1e;
    chip.sar[15] = 0x40000030;
    chip.sar[65] = 0x80000010;
    chip.clocks = 0x00400020;
    chip.reset = 0x10000003;
    for (unsigned i = 0; i < 4; ++i) {
        if (i == 1)
            continue;
        chip.version = i;
        CHECK_EQ(sample(2350, -1), S3_NO_BATTERY);
        CHECK_EQ(chip.writes, 0);
        released();
    }

    /* Differential fields are 181, 47, 21 and 50. Field 2 crosses a word. */
    chip.version = 1u | (181u << 21) | (7u << 29);
    chip.high = 5u | (21u << 3) | (50u << 9);
    chip.pad = 0xffffffffu;
    CHECK_EQ(s3_battery_step(&adc, -1), S3_ADC_PENDING);
    CHECK_EQ(chip.sar[3], 0x80040000);
    CHECK_EQ(chip.sar[5], 3u << 18);
    CHECK_EQ(chip.sar[15], 0x60000030);
    CHECK_EQ(chip.sar[65], 0xc0000010);
    CHECK_EQ(chip.oe, 1u << 20);
    CHECK_EQ(chip.pad & 0x180e2000, 0x80000);
    CHECK_EQ(chip.analogue[2], 0x42);
    CHECK_EQ(chip.analogue[1] * 256 + chip.analogue[0], 2309);
    CHECK_EQ(chip.writes, 4);
    for (int i = 0; i < 16; ++i) {
        chip.raw = i % 2 ? 2349 : 2350;
        CHECK_EQ(s3_battery_delay(&adc), 25);
        CHECK_EQ(s3_battery_step(&adc, -1), S3_ADC_PENDING);
        CHECK_EQ(chip.sar[3], 0x90060000);
        CHECK_EQ(s3_battery_delay(&adc), 1);
        CHECK_EQ(s3_battery_step(&adc, -1), i == 15 ? 65 : S3_ADC_PENDING);
        CHECK_EQ(chip.sar[3], 0x80040000);
    }
    released();

    CHECK_EQ(sample(1800, -1), 0);
    CHECK_EQ(sample(2250, -1), 25);
    CHECK_EQ(sample(2300, -1), 47);
    CHECK_EQ(sample(2350, 66), 66);
    CHECK_EQ(sample(2350, 67), 65);
    CHECK(adc.millivolts >= 3870 && adc.millivolts < 3950);
    CHECK_EQ(sample(2600, 0), 100);
    chip.reference = 0; /* 900 counts at the same reference voltage. */
    CHECK_EQ(sample(2115, -1), 65);
    for (unsigned i = 0; i < 16; ++i) {
        chip.raw = 2350;
        for (unsigned j = 0; j < 2 * (i + 1); ++j)
            CHECK_EQ(s3_battery_step(&adc, 65), S3_ADC_PENDING);
        chip.raw = i & 1 ? 4095 : 0;
        CHECK_EQ(s3_battery_step(&adc, 65), S3_NO_BATTERY);
        released();
    }
    CHECK_EQ(sample(65535, -1), S3_NO_BATTERY);
    CHECK_EQ(sample(4094, -1), S3_NO_BATTERY);
    CHECK_EQ(sample(80, -1), S3_NO_BATTERY);
    CHECK_EQ(adc.millivolts, 0);
    chip.mismatch = true;
    chip.analogue[0] = 0;
    CHECK_EQ(sample(2300, -1), S3_NO_BATTERY);
    released();
    chip.mismatch = false;
    chip.stuck = true;
    for (unsigned i = 0; i <= POLLS; ++i)
        CHECK_EQ(s3_battery_step(&adc, 65), S3_ADC_PENDING);
    CHECK_EQ(s3_battery_step(&adc, 65), S3_NO_BATTERY);
    released();
    chip.stuck = false;
    CHECK_EQ(sample(2115, -1), 65);
    released();

    /* The radio starts the temperature sensor during a burst: its clock is
     * in the same word as ours, and stays. So does whatever it switches off. */
    CHECK_EQ(s3_battery_step(&adc, -1), S3_ADC_PENDING);
    chip.sar[65] |= 1u << 29;
    chip.sar[65] &= ~0x10u;
    chip.sar[15] |= 1u << 3;
    s3_battery_yield();
    CHECK_EQ(chip.sar[65], 0xa0000000);
    CHECK_EQ(chip.sar[15], 0x40000038);
    chip.sar[65] = 0x80000010;
    chip.sar[15] = 0x40000030;

    /* A bus that never finishes ends the reading and leaves nothing on. */
    chip.bus_stuck = true;
    CHECK_EQ(sample(2300, -1), S3_NO_BATTERY);
    chip.bus_stuck = false;
    chip.lost = 0;
    released();
    CHECK_EQ(sample(2115, -1), 65);
    TEST_END();
}
