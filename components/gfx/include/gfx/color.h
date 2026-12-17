/* Colour arithmetic. */
#pragma once

#include "gfx/types.h"

/* Nearest RGB565. Greys are rounded to 5 bits first and green follows, so they have no tint. */
uint16_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b);

/* The grey that level 0 to 15 has over black. */
uint16_t gfx_grey(uint8_t level);

/* From `a` at t = 0 to `b` at t = 255. */
uint16_t gfx_mix565(uint16_t a, uint16_t b, uint8_t t);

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
