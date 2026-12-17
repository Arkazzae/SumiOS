/* Colour arithmetic. */
#pragma once

#include "gfx/types.h"

/* Nearest RGB565. Greys are rounded to 5 bits first and green follows, so they have no tint. */
uint16_t gfx_rgb(uint8_t r, uint8_t g, uint8_t b);

/* The grey that level 0 to 15 has over black. */
uint16_t gfx_grey(uint8_t level);

/* From `a` at t = 0 to `b` at t = 255. */
uint16_t gfx_mix565(uint16_t a, uint16_t b, uint8_t t);

/* High byte first, as the panel wants it. */
static inline uint16_t gfx_wire(uint16_t c)
{
    return (uint16_t)(c << 8 | c >> 8);
}
