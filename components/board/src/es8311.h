/* What the sound chip is told. Registers as in docs/hardware.md, section 5. Pure, so the volume
 * curve is tested on a computer. */
#pragma once

#include <stdint.h>

enum {
    ES_RESET = 0x00,
    ES_CLOCK = 0x01,
    ES_CLOCK_FACTORS = 0x02,
    ES_SERIAL_IN = 0x09,
    ES_POWER = 0x0d,
    ES_DAC_POWER = 0x12,
    ES_OUTPUT = 0x13,
    ES_DAC_VOLUME = 0x32,
    ES_DAC_RAMP = 0x37,
};

enum { VOLUME_MAX = 10, VOLUME_STEP_DB = 4 };

/* The DAC volume register for a level from 0 to VOLUME_MAX. 0xbf is 0 dB, as loud as M5Stack's own
 * firmware drives this speaker, and every step is 4 dB, which sounds about as large at every level.
 * 0 is the bottom of the register, -95.5 dB. */
static inline uint8_t es8311_volume(int level)
{
    if (level <= 0)
        return 0;
    level = level < VOLUME_MAX ? level : VOLUME_MAX;
    return (uint8_t)(0xbf - (VOLUME_MAX - level) * VOLUME_STEP_DB * 2);
}

/* The codec needs BCLK throughout both sequences. Delay after the write. */
typedef struct {
    uint8_t reg, value, wait_ms;
} es8311_write_t;

enum { ES_ADDRESS = 0x18 };

static const es8311_write_t es8311_wake[] = {
    {ES_RESET, 0x1f, 2},
    {ES_RESET, 0x00, 0},
    {ES_CLOCK, 0xb5, 0},         /* BCLK, DAC only. */
    {ES_CLOCK_FACTORS, 0x18, 0}, /* 32 bit clocks per frame, multiplied by 8. */
    {ES_SERIAL_IN, 0x0c, 0},     /* Philips I2S, left channel, 16 bits. */
    {ES_DAC_VOLUME, 0, 0},
    {ES_DAC_RAMP, 0x18, 0},      /* 0.25 dB every four frames. */
    {ES_POWER, 0x01, 0},
    {ES_DAC_POWER, 0, 0},
    {ES_OUTPUT, 0x10, 0},
    {ES_RESET, 0x80, 20},        /* Allow the analogue output to settle. */
};

static const es8311_write_t es8311_sleep[] = {
    {ES_DAC_VOLUME, 0, 40},      /* Fade out before removing power. */
    {ES_DAC_POWER, 0x02, 0},
    {ES_POWER, 0xfc, 0},
    {ES_RESET, 0x1f, 0},
};

enum {
    ES_WAKE_COUNT = sizeof es8311_wake / sizeof *es8311_wake,
    ES_SLEEP_COUNT = sizeof es8311_sleep / sizeof *es8311_sleep,
};
