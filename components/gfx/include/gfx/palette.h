/* The colours of a background, from a picture or from one colour, as docs/design.md describes:
 * the main hue on the left, a related one at most 42 degrees away on the right, darker below, and
 * never so bright that white text has less than 7:1. Whole numbers only, so every device gives
 * the same colours. */
#pragma once

#include "gfx/shape.h"
#include "gfx/stream.h"

/* From a 96 x 96 picture. */
void gfx_palette(const gfx_image_t *picture, gfx_backdrop_t *out);

/* From one RGB565 colour, for a picture the system draws in that colour. */
void gfx_palette_colour(uint16_t colour, gfx_backdrop_t *out);
