#pragma once
#include <stdbool.h>
#include <stdint.h>

/* SPI mode 0, software CS. A NULL transmit buffer sends ones on MOSI. */
void card_spi_start(void);
void card_spi_fast(void);
void card_spi_select(bool active);
bool card_spi_transfer(const uint8_t *tx, uint8_t *rx, unsigned count);
void card_spi_stop(void);

/* Finish a block whose first 'got' bytes are already in dst.
 * Return its full CRC, or -1 on a failed transfer. */
int card_spi_block(uint8_t *dst, unsigned got, unsigned size);

/* CRC-16 with the polynomial 0x1021, a byte at a time and without a table. */
static inline uint16_t card_crc16(unsigned crc, const uint8_t *p, unsigned size)
{
    while (size--) {
        unsigned x = (crc >> 8 & 255) ^ *p++;
        x ^= x >> 4;
        crc = crc << 8 ^ x << 12 ^ x << 5 ^ x;
    }
    return (uint16_t)crc;
}
