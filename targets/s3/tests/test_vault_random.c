/* Exercise the same register sequence as the board, including a request
 * that interrupts a GPIO10 conversion. No randomness is measured here. */
#include "test.h"
#include <string.h>
#define S3_CLOCK_SWITCH
unsigned s3_ticks_us;
#define S3_ADC_TEST
#include "../battery.c"

static uint32_t radio, oscillator, digital[32], value;
static unsigned reads, elapsed, lose_clock;
static bool repeat;

static uint32_t *rng_reg(uint32_t address)
{
    if (address == 0x60026014)
        return &radio;
    if (address == 0x60008074)
        return &oscillator;
    if (address == 0x6003507c) {
        CHECK(chip.clocks & ADC_CLOCK);
        CHECK(!(chip.reset & ADC_CLOCK));
        CHECK(chip.sar[4] >> 31);
        CHECK(!(chip.sar[13] >> 31));
        CHECK_EQ(chip.analogue[7], 0x74); /* bits 7 to 5 as they were */
        CHECK(radio & (1u << 15));
        CHECK(oscillator & (1u << 10));
        CHECK_EQ(digital[6], 0xafffff);
        CHECK_EQ(digital[10], 0xafffff);
        CHECK(digital[1] & (1u << 24));
        CHECK(elapsed >= (reads ? 100u : 500u));
        /* APB_SARADC_CLK_SEL 2 is the APB clock. Kilohertz at the converters. */
        CHECK_EQ(digital[28] >> 21 & 3, 2);
        unsigned apb = s3_ticks_us == 40 ? 40000 : 80000;
        CHECK_EQ(apb / ((digital[28] & 255) + 1) / (digital[0] >> 7 & 255), 3333);
        elapsed = 0;
        if (++reads == lose_clock)
            digital[28] = 0;
        if (!repeat)
            ++value;
        return &value;
    }
    if (address >= 0x60040000 && address < 0x60040080)
        return digital + (address - 0x60040000) / 4;
    return adc_reg(address);
}

static void settle(unsigned us) { elapsed += us; }
#define S3_RANDOM_MODEL
#define RNG_REG(addr) (*rng_reg(addr))
#include "../vault_random.c"

static bool request(void)
{
    uint32_t old[32];
    memcpy(old, digital, sizeof old);
    uint8_t bytes[66];
    memset(bytes, 0x77, sizeof bytes);
    reads = elapsed = 0;
    bool ok = vault_random(bytes + 1, 64);
    CHECK_EQ(bytes[0], 0x77);
    CHECK_EQ(bytes[65], 0x77);
    if (ok) {
        CHECK_EQ(reads, 33);
        CHECK(memcmp(bytes + 1, bytes + 33, 32));
    }
    CHECK(!memcmp(digital, old, sizeof old));
    CHECK_EQ(radio, 0x100);
    CHECK_EQ(oscillator, 7);
    CHECK_EQ(chip.analogue[7], 0x65);
    CHECK_EQ(chip.mask, 1u << 18);
    CHECK_EQ(chip.enable, 0);
    CHECK_EQ(chip.clocks, 32);
    CHECK_EQ(chip.reset, ADC_CLOCK);
    CHECK_EQ(chip.sar[15], 0x41);
    CHECK_EQ(chip.sar[65], 0x200);
    CHECK_EQ(chip.sar[4], 0);
    CHECK_EQ(chip.sar[13], 1u << 31);
    return ok;
}

static void requests(void)
{
    memset(&chip, 0, sizeof chip);
    chip.version = 1;
    chip.reference = 100u << 1;
    chip.raw = 2350;
    radio = 0x100;
    oscillator = 7;
    chip.analogue[7] = 0x65;
    chip.mask = 1u << 18;
    chip.clocks = 32;
    chip.reset = ADC_CLOCK;
    chip.sar[15] = 0x41;
    chip.sar[65] = 0x200;
    chip.sar[13] = 1u << 31;
    for (unsigned i = 0; i < 32; ++i)
        digital[i] = i * 31;

    s3_battery_t b = {0};
    CHECK_EQ(s3_battery_step(&b, -1), S3_ADC_PENDING);
    CHECK_EQ(s3_battery_step(&b, -1), S3_ADC_PENDING);
    CHECK(chip.sar[3] & START);
    CHECK(request());
    CHECK_EQ(b.pending, 0);
    CHECK_EQ(chip.sar[3], DISCONNECTED);
    int result = S3_ADC_PENDING;
    for (int i = 0; i < 40 && result == S3_ADC_PENDING; ++i)
        result = s3_battery_step(&b, -1);
    CHECK_EQ(result, 65);
    repeat = true;
    CHECK(!request());
    repeat = false;
    lose_clock = 28;
    CHECK(!request());
    lose_clock = 0;
    chip.mismatch = true;
    CHECK(!request());
    CHECK_EQ(reads, 0);
    chip.mismatch = false;
    chip.bus_stuck = true;
    CHECK(!request());
    CHECK_EQ(reads, 0);
    CHECK_EQ(chip.lost, 1); /* gives up after the first command */
    chip.bus_stuck = false;
    digital[1] |= 1u << 24;
    CHECK(!request());
    CHECK_EQ(reads, 0);
    digital[1] &= ~(1u << 24);
    chip.lost = 0;
    CHECK(request());
    CHECK_EQ(chip.lost, 0);
}

int main(void)
{
    for (s3_ticks_us = 40; s3_ticks_us <= 240; s3_ticks_us += 40)
        if (s3_ticks_us != 120 && s3_ticks_us != 200)
            requests();
    TEST_END();
}
