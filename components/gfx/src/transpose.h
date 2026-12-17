/* Rows into columns. The only step that every pixel of an app goes through. */
#pragma once

#include "gfx/types.h"

/* Turns `n` columns of an app layer, GFX_ROWS rows that are GFX_W pixels apart, into `n` columns of
 * GFX_ROWS pixels. `n` is a multiple of 8, both blocks are aligned to 16 bytes. */
void gfx_transpose(const uint16_t *rows, int n, uint16_t *columns);
