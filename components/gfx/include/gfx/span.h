/* Shapes row by row, for code that composes pictures. Apps draw with shape.h. */
#pragma once

#include "gfx/types.h"

/* One row of a shape: partly covered pixels, a solid run, partly covered pixels.
 * The edges cover x0 to solid0 and solid1 to x1. An empty row has x0 == x1. The run has the
 * coverage `fill`, which is 255 unless the shape starts or ends inside the row. */
enum { GFX_EDGE_MAX = 64 };
typedef struct {
    int16_t x0, solid0, solid1, x1;
    uint8_t fill;
    uint8_t left[GFX_EDGE_MAX];
    uint8_t right[GFX_EDGE_MAX];
} gfx_span_t;

/* Coverage of pixel row `y`. */
void gfx_round_span(const gfx_round_t *r, int y, gfx_span_t *out);
