/* Filled shapes with smooth edges. */
#pragma once

#include "gfx/surface.h"

/* The corner of a gfx_round_t is a superellipse: the curve starts 1.28 radii from the corner and has
 * the exponent 2.668, so the edge has no visible joint. The radius is limited to half the shorter side
 * divided by 1.28, and to 128 px. */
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
