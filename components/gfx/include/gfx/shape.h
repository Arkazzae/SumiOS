/* Filled shapes with smooth edges. */
#pragma once

#include "gfx/surface.h"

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

/* Coverage of pixel row `y`. The corner is a superellipse: the curve starts 1.28 radii from the
 * corner and has the exponent 2.668, so the edge has no visible joint. The radius is limited to
 * half the shorter side divided by 1.28, and to 128 px. */
void gfx_round_span(const gfx_round_t *r, int y, gfx_span_t *out);

void gfx_round(gfx_surface_t *s, const gfx_round_t *r, gfx_ink_t ink);
void gfx_rect(gfx_surface_t *s, int x, int y, int w, int h, gfx_ink_t ink);

/* RGB565 picture, native byte order. `stride` counts pixels. */
typedef struct {
    const uint16_t *pixels;
    int16_t w, h;
    int16_t stride;
} gfx_image_t;

/* Draws a picture at whole pixels on an RGB565 surface, with rounded corners. */
void gfx_image(gfx_surface_t *s, const gfx_image_t *im, int x, int y, gfx_fx_t radius);
