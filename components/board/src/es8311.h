/* What the sound chip is told. Registers as in docs/hardware.md, section 5. Pure, so the volume
 * curve is tested on a computer. */
#pragma once

#include <stdbool.h>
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

typedef struct {
    uint8_t reg, value;
    uint16_t wait_ms; /* After the write. */
} es8311_write_t;

enum { ES_ADDRESS = 0x18 };

/* The amplifier has no enable line and hears every step of the bias at the output, and the DAC going
 * on and off as well. So both are raised once and then left standing. Only es8311_charge and
 * es8311_down change ES_POWER, ES_OUTPUT, ES_RESET or ES_DAC_POWER. The codec needs BCLK throughout
 * the sequences, and none while it is parked.
 *
 * Raises the bias with the DAC off. The output changes to its strong driver when the bias stands,
 * and the DAC comes last. The documents give no time for the charge. */
static const es8311_write_t es8311_charge[] = {
    {ES_RESET, 0x1f, 2},
    {ES_RESET, 0x00, 0},
    {ES_CLOCK, 0xb5, 0},
    {ES_CLOCK_FACTORS, 0x18, 0}, /* 32 bit clocks per frame, multiplied by 8. */
    {ES_DAC_VOLUME, 0, 0},
    {ES_DAC_POWER, 0x02, 0},
    {ES_OUTPUT, 0x00, 0},
    {ES_RESET, 0x80, 0},
    {ES_POWER, 0x01, 100},       /* Charge at normal speed. The chip turns 1 into 2 by itself. */
    {ES_OUTPUT, 0x10, 0},
    {ES_DAC_POWER, 0, 0},
};

/* The bias stands: only the clocks and the format. Recording changes ES_CLOCK. */
static const es8311_write_t es8311_play[] = {
    {ES_CLOCK, 0xb5, 0},         /* BCLK, DAC only. */
    {ES_CLOCK_FACTORS, 0x18, 0},
    {ES_SERIAL_IN, 0x0c, 0},     /* Philips I2S, left channel, 16 bits. */
    {ES_DAC_VOLUME, 0, 0},
    {ES_DAC_RAMP, 0x18, 0},      /* 0.25 dB every four frames. */
    {ES_DAC_POWER, 0, 10},       /* It is on, unless a system before this one left it off. */
};

/* After the last sound: only the fade. Then BCLK stops, and the bias and the DAC stay. */
static const es8311_write_t es8311_park[] = {
    {ES_DAC_VOLUME, 0, 40},
};

/* All power off, for a dark screen and after a failure. The bias falls while the analogue part
 * still holds the output. */
static const es8311_write_t es8311_down[] = {
    {ES_DAC_VOLUME, 0, 40},
    {ES_DAC_POWER, 0x02, 10},
    {ES_OUTPUT, 0x00, 10},
    {ES_POWER, 0x00, 500},
    {ES_POWER, 0xfc, 10},
    {ES_RESET, 0x1f, 0},
};

enum {
    ES_CHARGE_COUNT = sizeof es8311_charge / sizeof *es8311_charge,
    ES_PLAY_COUNT = sizeof es8311_play / sizeof *es8311_play,
    ES_PARK_COUNT = sizeof es8311_park / sizeof *es8311_park,
    ES_DOWN_COUNT = sizeof es8311_down / sizeof *es8311_down,
    ES_POWER_OFF = 0xfc,
};

/* Whether the bias stands, from what the chip says. A restart of the system finds it as it was. */
static inline bool es8311_stands(uint8_t reset, uint8_t power, uint8_t output)
{
    return reset == 0x80 && !(power & 0xfc) && (power & 3) && output == 0x10;
}
