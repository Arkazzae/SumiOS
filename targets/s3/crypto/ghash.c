/* SP 800-38D Algorithm 1. Scan all 128 bits in fixed order with no
 * secret-indexed tables. */
#include "ghash.h"

static uint32_t word(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void s3_ghash(uint32_t y[4], const uint32_t h[4], const uint8_t block[16])
{
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint32_t x[4] = {0};
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t bits = y[i] ^ word(block + 4 * i);
        for (unsigned j = 0; j < 32; ++j) {
            uint32_t mask = 0u - (bits >> 31);
            x[0] ^= mask & a;
            x[1] ^= mask & b;
            x[2] ^= mask & c;
            x[3] ^= mask & d;
            uint32_t reduce = (0u - (d & 1u)) & 0xe1000000u;
            d = d >> 1 | c << 31;
            c = c >> 1 | b << 31;
            b = b >> 1 | a << 31;
            a = (a >> 1) ^ reduce;
            bits <<= 1;
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        y[i] = x[i];
        ((volatile uint32_t *)x)[i] = 0;
    }
}
