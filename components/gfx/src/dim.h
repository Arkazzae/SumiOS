/* One opacity for every pixel below a sheet. */
#pragma once

#include <stdint.h>

/* Scales consecutive groups of 16 RGB565 pixels by keep / 64, as gfx_scale565. The first
 * pixel is aligned to 16 bytes. keep is in 0 to 64. */
void gfx_dim(uint16_t *pixels, unsigned groups, unsigned keep);
