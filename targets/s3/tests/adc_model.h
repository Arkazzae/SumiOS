/* Script the ADC at the register boundary in host tests and session.raw. */
#pragma once
#include "../radio/phy/analog.h"
#include <stddef.h>

static struct {
    uint32_t version, high, reference, sar[66], clocks, reset, pad, oe, mask, enable;
    uint8_t analogue[8];
    unsigned writes, raw, lost;
    uint32_t command;
    bool stuck, mismatch, bus_stuck;
} chip = {.version = 1, .reference = 100u << 1, .raw = 2350};

static uint32_t *adc_reg(uint32_t address)
{
    switch (address) {
    case 0x6000706c: return &chip.version;
    case 0x60007070: return &chip.high;
    case 0x60007078: return &chip.reference;
    case 0x6000e044: return &chip.mask;
    case 0x6000e048: return &chip.enable;
    case 0x600c0018: return &chip.clocks;
    case 0x600c0020: return &chip.reset;
    case 0x600084ac: return &chip.pad;
    case 0x60008414: return &chip.oe;
    case 0x6000880c:
        if (!chip.stuck && chip.sar[3] == 0x90060000u)
            chip.sar[3] |= (1u << 16) | chip.raw;
        break;
    }
    return &chip.sar[(address - 0x60008800u) / 4];
}

#define ADC_REG(addr) (*adc_reg(addr))

/* The analogue bus: a command word names block, register, direction and data.
 * It works at once unless stuck, and only through the open gate. */
static uint32_t adc_bus_read(void *context, uint32_t address)
{
    (void)context;
    return address == 0x6000e000u ? chip.command | (chip.bus_stuck ? 1u << 25 : 0) : *adc_reg(address);
}

static void adc_bus_write(void *context, uint32_t address, uint32_t v)
{
    (void)context;
    if (address != 0x6000e000u) {
        *adc_reg(address) = v;
        return;
    }
    unsigned reg = v >> 8 & 0xff;
    bool open = (v & 0xff) == 0x69 && v & 1u << 26 && reg < sizeof chip.analogue &&
                chip.enable & 1u << 16 && !chip.bus_stuck;
    chip.command = v & 0xffffu;
    if (!open) {
        ++chip.lost;
    } else if (v & 1u << 24) {
        if (!chip.mismatch) /* else the write does not land */
            chip.analogue[reg] = (uint8_t)(v >> 16);
        ++chip.writes;
    } else if (chip.mask & 1u << 18) {
        ++chip.lost;
    } else {
        chip.command |= (uint32_t)chip.analogue[reg] << 16;
    }
}

static const phy_io_t adc_io = {adc_bus_read, adc_bus_write, NULL};
#define ADC_IO (&adc_io)
#define RNG_IO (&adc_io)
