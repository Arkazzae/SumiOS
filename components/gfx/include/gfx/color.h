/* Colour arithmetic. */
#pragma once

#include "gfx/types.h"

/* Nearest RGB565. Greys are rounded to 5 bits first and green follows, so they have no tint. */
uint16_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b);

/* The grey that level 0 to 15 has over black. */
uint16_t gfx_grey(uint8_t level);

/* v / 255 without a division, exact for v < 65535. */
static inline unsigned gfx_div255(unsigned v)
{
    return (v + 1 + (v >> 8)) >> 8;
}

/* From `a` at t = 0 to `b` at t = 255. */
static inline uint16_t gfx_mix565(uint16_t a, uint16_t b, uint8_t t)
{
    /* Spread the channels over 32 bits so that one multiplication serves all three: green moves up and
     * leaves five free bits above each channel. 255 becomes 32, the ends stay exact. */
    uint32_t wide_a = (a | (uint32_t)a << 16) & 0x07e0f81f;
    uint32_t wide_b = (b | (uint32_t)b << 16) & 0x07e0f81f;
    uint32_t w = gfx_div255(t * 32u + 127);
    uint32_t mixed = (wide_a * (32 - w) + wide_b * w + 0x02008010) >> 5 & 0x07e0f81f;
    return (uint16_t)(mixed | mixed >> 16);
}

/* The two operations below define how layers are combined. Assembly has to match them bit for bit.
 * Weights are in 1/64, and every channel is cut down, not rounded. */

/* `p` times w / 64, for w from 0 to 64. */
static inline uint16_t gfx_scale565(uint16_t p, unsigned w)
{
    uint32_t red_blue = (p & 0xf81fu) * w >> 6 & 0xf81f;
    uint32_t green = (p & 0x07e0u) * w >> 6 & 0x07e0;
    return (uint16_t)(red_blue | green);
}

/* Weight of a level of white, 0 to 15. Over black it gives exactly gfx_grey(level). */
static inline unsigned gfx_white_weight(unsigned level)
{
    return level * 4 + (level >> 3) * 3;
}

/* White over a pixel. The colour is turned around, scaled and turned back, so no channel can overflow. */
static inline uint16_t gfx_white565(uint16_t p, unsigned level)
{
    return (uint16_t)~gfx_scale565((uint16_t)~p, 64 - gfx_white_weight(level));
}
