#pragma once

#include "gfx/surface.h"

/* The small launcher in two steps: once into a packed 240 x 135 GFX_WHITE4
 * layer, then its greys onto the clip of a 240 x 135 RGB565 surface, whose x
 * and width are even. The layer may lie at the start of the surface's pixels.
 * Offset moves the selected tile in pixels. */
enum { S3_TILE_STEP = 69 };
void s3_launcher_layer(gfx_surface_t *layer, unsigned selection, int offset, const char *storage,
                       int battery);
void s3_launcher_expand(gfx_surface_t *surface, const uint8_t *packed);
