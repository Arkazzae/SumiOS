/* Analog bus master. Command word: block in bits 7:0, register in 15:8,
 * data in 23:16, bit 24 write, bit 25 busy, bit 26 set on every command.
 * Blocks 0x62-0x64, 0x67 and 0x6B sit on master 1, all others on
 * master 0. Before a read the block's gate bit in ANA_CONFIG is the only
 * clear bit; writes go through with any gate. ANA_CONFIG2 bits 16:9 are
 * set before every command. Sources: notes/phy.md, "Analog blocks". */
#include "analog.h"
#include <stddef.h>

uint32_t analog_mmio_read(const analog_t *a, uint32_t address)
{
    if (a->io)
        return a->io->read(a->context, address);
    return *(volatile uint32_t *)(uintptr_t)address;
}

void analog_mmio_write(const analog_t *a, uint32_t address, uint32_t value)
{
    if (a->io)
        a->io->write(a->context, address, value);
    else
        *(volatile uint32_t *)(uintptr_t)address = value;
}

void analog_delay(const analog_t *a, unsigned us)
{
    if (a->io) {
        a->io->delay_us(a->context, us);
        return;
    }
    /* An iteration loads the counter twice, stores it once, adds and
     * branches, with a memw before each access: eight instructions, so 80
     * of them last a microsecond or more up to 640 MHz. */
    for (volatile unsigned i = 0; i < us * 80u; i++)
        ;
}

uint32_t analog_gate(uint8_t block)
{
    switch (block) {
    case 0x61: return 1u << 22;
    case 0x62: return 1u << 11;
    case 0x63: return 1u << 9;
    case 0x64: return 1u << 8;
    case 0x65: return 1u << 16;
    case 0x66: return 1u << 17;
    case 0x67: return 1u << 10;
    case 0x68: return 1u << 15;
    case 0x69: return 1u << 18;
    case 0x6A: return 1u << 13;
    case 0x6B: return 1u << 12;
    case 0x6D: return 1u << 14;
    default: return 0;
    }
}

unsigned analog_host(uint8_t block)
{
    switch (block) {
    case 0x62: case 0x63: case 0x64: case 0x67: case 0x6B:
        return 1;
    default:
        return 0;
    }
}

static uint32_t command(analog_t *a, uint8_t block, uint32_t word)
{
    uint32_t enable = analog_mmio_read(a, ANALOG_ENABLE);
    analog_mmio_write(a, ANALOG_ENABLE, (enable & 0xfffe000fu) | 0x0001fe00u);
    uint32_t host = analog_host(block) ? ANALOG_HOST1 : ANALOG_HOST0;
    analog_mmio_write(a, host, word | ANALOG_COMMAND);
    for (unsigned i = 0; i < PHY_SPIN; i++) {
        uint32_t v = analog_mmio_read(a, host);
        if (!(v & ANALOG_BUSY))
            return v;
    }
    a->timed_out = true;
    return 0;
}

uint8_t analog_read(analog_t *a, uint8_t block, uint8_t reg)
{
    analog_mmio_write(a, ANALOG_GATE, ~analog_gate(block));
    return (uint8_t)(command(a, block, block | (uint32_t)reg << 8) >> 16);
}

void analog_write(analog_t *a, uint8_t block, uint8_t reg, uint8_t value)
{
    command(a, block, block | (uint32_t)reg << 8 | (uint32_t)value << 16 | ANALOG_WRITE);
}

void analog_write_bits(analog_t *a, uint8_t block, uint8_t reg, unsigned msb, unsigned lsb,
                       uint8_t value)
{
    uint8_t mask = (uint8_t)(((2u << msb) - 1) & ~((1u << lsb) - 1));
    uint8_t old = analog_read(a, block, reg);
    analog_write(a, block, reg, (uint8_t)((old & ~mask) | ((unsigned)value << lsb & mask)));
}
