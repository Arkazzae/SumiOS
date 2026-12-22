/* The internal analog bus (regi2c) of the ESP32-S3. Analog blocks such as
 * the BBPLL, the RF PLL and the RF front end hang off two bus masters in
 * I2C_ANA_MST. Every poll is bounded. See ../notes/phy.md, "Analog
 * blocks (regi2c)".
 *
 * The bus has no lock. Its users are the PHY, the battery (battery.c) and the
 * random source (vault_random.c), and all of them run in turns of the one
 * scheduler. So: never from an interrupt or the second core, and no turn is
 * given back between the gate and the end of a command, nor between the read
 * and the write of a register. ANALOG_GATE and ANALOG_ENABLE hold nothing to
 * rely on after somebody else's turn. See the notes, "Who uses the analog bus". */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "phy.h"

enum {
    ANALOG_BASE = 0x6000E000u,
    ANALOG_HOST0 = ANALOG_BASE + 0x000,
    ANALOG_HOST1 = ANALOG_BASE + 0x004,
    ANALOG_CONF0 = ANALOG_BASE + 0x040,  /* I2C_MST_ANA_CONF0, bit 24 BBPLL done */
    ANALOG_GATE = ANALOG_BASE + 0x044,   /* ANA_CONFIG: a clear bit opens a block */
    ANALOG_ENABLE = ANALOG_BASE + 0x048, /* ANA_CONFIG2 */
    ANALOG_BUSY = 1u << 25,
    ANALOG_WRITE = 1u << 24,
    ANALOG_COMMAND = 1u << 26,
};

enum {
    BLOCK_ULP = 0x61,
    BLOCK_RFPLL = 0x62,
    BLOCK_SDM = 0x63,
    BLOCK_RXFE = 0x64,
    BLOCK_BBPLL = 0x66,
    BLOCK_TOP = 0x67,
    BLOCK_SAR = 0x69,
    BLOCK_BIAS = 0x6A,
    BLOCK_PA = 0x6B,
};

typedef struct {
    const phy_io_t *io;
    void *context;
    bool timed_out;   /* sticky: some access never finished */
} analog_t;

uint32_t analog_mmio_read(const analog_t *a, uint32_t address);
void analog_mmio_write(const analog_t *a, uint32_t address, uint32_t value);
void analog_delay(const analog_t *a, unsigned us);

/* Gate bit in ANA_CONFIG for a block, 0 if the block has none. */
uint32_t analog_gate(uint8_t block);
/* Bus master 0 or 1 for a block. */
unsigned analog_host(uint8_t block);

uint8_t analog_read(analog_t *a, uint8_t block, uint8_t reg);
void analog_write(analog_t *a, uint8_t block, uint8_t reg, uint8_t value);
/* Write bits msb..lsb of a register, keep the others. */
void analog_write_bits(analog_t *a, uint8_t block, uint8_t reg, unsigned msb, unsigned lsb,
                       uint8_t value);
