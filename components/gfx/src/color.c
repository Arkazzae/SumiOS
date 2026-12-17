#include "gfx/color.h"

/* v / 255 * max, rounded. */
static inline unsigned scale(unsigned v, unsigned max)
{
    return (v * max * 2 + 255) / 510;
}

static inline uint16_t pack(unsigned r5, unsigned g6, unsigned b5)
{
    return (uint16_t)(r5 << 11 | g6 << 5 | b5);
}

/* The 6-bit green that has the same brightness as a 5-bit red and blue. */
static inline unsigned grey_green(unsigned v5)
{
    return v5 * 2 + (v5 >> 4);
}

uint16_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    unsigned r5 = scale(r, 31);
    unsigned g6 = r == g && g == b ? grey_green(r5) : scale(g, 63);
    return pack(r5, g6, scale(b, 31));
}

uint16_t gfx_grey(uint8_t level)
{
    uint8_t v = (uint8_t)((level & 15) * 17);
    return gfx_rgb(v, v, v);
}

uint16_t gfx_mix565(uint16_t a, uint16_t b, uint8_t t)
{
    /* Spread the channels over 32 bits so that one multiplication serves all three: green moves up and
     * leaves five free bits above each channel. 255 becomes 32, the ends stay exact. */
    uint32_t wide_a = (a | (uint32_t)a << 16) & 0x07e0f81f;
    uint32_t wide_b = (b | (uint32_t)b << 16) & 0x07e0f81f;
    uint32_t w = (t * 32u + 127) / 255;
    uint32_t mixed = (wide_a * (32 - w) + wide_b * w + 0x02008010) >> 5 & 0x07e0f81f;
    return (uint16_t)(mixed | mixed >> 16);
}
