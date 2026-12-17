#pragma once

#include "gfx/stream.h"

/* Draws `n` columns of the background from `x`, GFX_ROWS pixels apart. */
void gfx_backdrop(const gfx_backdrop_t *b, int x, int n, uint16_t *out);
