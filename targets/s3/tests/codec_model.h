/* The ES8311 as the drivers see it: its registers, and what its output does. The amplifier hears
 * every step of the bias and of the DAC, so a write that would make one fails the test. Which writes
 * do is from docs/hardware.md, section 5. */
#pragma once

#include "es8311.h"
#include "test.h"
#include <string.h>

enum { CODEC_CHARGE = 100, CODEC_DISCHARGE = 500 }; /* Milliseconds the bias needs. */

static struct {
    uint8_t regs[256];
    uint32_t since;          /* The last change of ES_POWER. */
    unsigned writes, moves;  /* `moves`: writes that move the bias or change the DAC's power. */
    unsigned nack;           /* The write that gets no answer, from 1. */
    bool failed, silent;     /* `silent`: no read is answered. */
} codec;

/* As after power-on. */
static void codec_reset(void)
{
    memset(&codec, 0, sizeof codec);
    codec.regs[ES_RESET] = 0x1f;
    codec.regs[ES_POWER] = 0xfc;
    codec.regs[0x0e] = 0x6a;
    codec.regs[ES_DAC_POWER] = 0x02;
}

static bool codec_powered(void)
{
    return !(codec.regs[ES_POWER] & 0xfc) && (codec.regs[ES_POWER] & 3);
}

/* Left standing by an earlier run of the system. */
static inline void codec_stand(uint32_t now)
{
    codec.regs[ES_RESET] = 0x80;
    codec.regs[ES_POWER] = 0x02;
    codec.regs[ES_OUTPUT] = 0x10;
    codec.regs[ES_DAC_POWER] = 0;
    codec.since = now - CODEC_CHARGE;
}

static bool codec_write(uint8_t reg, uint8_t value, uint32_t now)
{
    bool charged = codec_powered() && now - codec.since >= CODEC_CHARGE;
    bool strong = codec.regs[ES_OUTPUT] & 0x10, dac = !(codec.regs[ES_DAC_POWER] & 2);
    codec.moves += reg == ES_RESET || reg == ES_POWER || reg == ES_OUTPUT ||
                   (reg == ES_DAC_POWER && value != codec.regs[reg]);
    if (++codec.writes == codec.nack) {
        codec.failed = true;
        return false;
    }
    /* After a failure the driver only gets the chip off. */
    if (!codec.failed) {
        if (reg == ES_OUTPUT && (value & 0x10))
            CHECK(charged);
        if (reg == ES_DAC_POWER && !(value & 2))
            CHECK(charged && strong);
        if (reg == ES_POWER && codec_powered())
            CHECK(!strong && !dac);
        if (reg == ES_POWER && value == ES_POWER_OFF && codec.regs[reg] != ES_POWER_OFF)
            CHECK(codec.regs[reg] == 0 && now - codec.since >= CODEC_DISCHARGE);
        if (reg == ES_RESET && value != 0x80)
            CHECK(!codec_powered() || !strong);
    }
    codec.regs[reg] = value;
    if (reg == ES_POWER)
        codec.since = now;
    return true;
}

static bool codec_read(uint8_t reg, uint8_t *value, uint32_t now)
{
    if (codec.silent)
        return false;
    *value = codec.regs[reg];
    if (reg == ES_POWER && *value == 1 && now - codec.since >= CODEC_CHARGE)
        *value = 2;
    return true;
}
