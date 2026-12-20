/* Script the ADC at the register boundary in host tests and session.raw. */
#pragma once

static struct {
    uint32_t version, high, reference, sar[66], clocks, reset, pad, oe, mask, enable;
    uint8_t analogue[8];
    unsigned writes, raw;
    bool stuck, mismatch;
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

static uint8_t bits(uint8_t block, uint8_t host, uint8_t reg, uint8_t high, uint8_t low)
{
    if (block != 0x69 || host != 1 || reg >= sizeof chip.analogue || low > high || high > 7 ||
        (chip.mask & (1u << 18)) || !(chip.enable & (1u << 16)))
        return 0;
    return (2u << high) - (1u << low);
}

static void rom_analog_write(uint8_t block, uint8_t host, uint8_t reg,
                             uint8_t high, uint8_t low, uint8_t value)
{
    uint8_t mask = bits(block, host, reg, high, low);
    if (mask) {
        chip.analogue[reg] = (chip.analogue[reg] & ~mask) | ((value << low) & mask);
        ++chip.writes;
    }
}

static uint8_t rom_analog_read(uint8_t block, uint8_t host, uint8_t reg,
                               uint8_t high, uint8_t low)
{
    uint8_t mask = bits(block, host, reg, high, low);
    return mask && !chip.mismatch ? (chip.analogue[reg] & mask) >> low : 255;
}
