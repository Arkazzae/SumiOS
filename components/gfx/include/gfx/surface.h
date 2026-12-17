/* A block of pixels that can be drawn on.
 *
 * The caller owns the memory. Nothing in gfx allocates. */
#pragma once

#include "gfx/types.h"

typedef struct {
    void *pixels;
    int16_t w, h;
    uint16_t stride; /* Bytes from one row to the next. */
    gfx_format_t format;
    gfx_rect_t clip;          /* Drawing outside is ignored. Always inside the surface. */
    int16_t dirty_x0, dirty_x1; /* Columns touched since the last reset, x1 not included. */
} gfx_surface_t;

#define GFX_STRIDE_WHITE4(w) (((w) + 1) / 2)
#define GFX_STRIDE_RGB565(w) ((w) * 2)

/* What to draw with. `value` is a level 0 to 15 on GFX_WHITE4 and a pixel on GFX_RGB565. */
typedef struct {
    uint16_t value;
    uint8_t alpha;
} gfx_ink_t;

/* The whole surface starts as the clip and as dirty. Pixels are left alone. */
void gfx_surface_init(gfx_surface_t *s, void *pixels, int w, int h, gfx_format_t format);

/* Sets the clip to the part of `r` that is inside the surface. NULL means all of it. */
void gfx_surface_clip(gfx_surface_t *s, const gfx_rect_t *r);

void gfx_surface_clean(gfx_surface_t *s);

/* Marks columns x0 to x1, x1 not included, as changed, for pixels written without gfx. */
void gfx_surface_dirty(gfx_surface_t *s, int x0, int x1);

/* Fills the clip, ignoring alpha. */
void gfx_clear(gfx_surface_t *s, uint16_t value);

/* Blends `n` pixels of row `y` from `x`. `cover` is 0 to 255 per pixel, NULL means fully covered.
 * Clips, and marks the columns dirty. Every shape, glyph and icon ends here. */
void gfx_blend_row(gfx_surface_t *s, int x, int y, int n, const uint8_t *cover, gfx_ink_t ink);
