/* The system layer over everything under it. The last step of combining the layers. */
#pragma once

#include "gfx/types.h"

/* Puts `n` columns of a GFX_WHITE4 layer, 240 x 135 and aligned to 4 bytes, over `n` columns of
 * GFX_ROWS pixels from column `x`, with gfx_white565. `x` and `n` are multiples of 8, `columns` is
 * aligned to 16 bytes. The last row of each column is left as it is. */
void gfx_white(const uint8_t *layer, int x, int n, uint16_t *columns);
