/* Combines the layers while a frame is being sent.
 *
 * The panel refreshes the picture column by column from the left, so frames are sent the same way and
 * the picture never tears. docs/rendering.md explains why. */
#pragma once

#include "gfx/shape.h"
#include "gfx/types.h"

enum { GFX_STREAM_COLUMNS = 16 };

/* Fifteen colours blended into a smooth surface that fills the screen. */
typedef struct {
    uint8_t rgb[3][5][3];
} gfx_backdrop_t;

/* A picture above the background, cut at the edges of the screen. */
typedef struct {
    gfx_image_t image;
    int16_t x, y;
    gfx_fx_t radius;
} gfx_picture_t;

/* Everything an app draws, as RGB565 or as one byte per pixel with a palette. 240 x 135, no padding. */
typedef struct {
    const uint16_t *rgb565;
    const uint8_t *indexed; /* Used when rgb565 is NULL. */
    const uint16_t *palette;
} gfx_app_layer_t;

/* From back to front:
 *   app, or backdrop, or black
 *   pictures
 *   dim: 0 leaves everything above as it is, 255 makes it black
 *   sheet: a black shape behind a dialog or a notification
 *   white: the system layer */
typedef struct {
    const gfx_app_layer_t *app;
    const gfx_backdrop_t *backdrop;
    const gfx_picture_t *pictures;
    uint8_t picture_count;
    uint8_t dim;
    const gfx_round_t *sheet;
    const uint8_t *white; /* GFX_WHITE4, 240 x 135. NULL when the system shows nothing. */
} gfx_scene_t;

/* Writes `n` columns from `x`, each from top to bottom, high byte first. `n` is at most
 * GFX_STREAM_COLUMNS and `out` holds n * GFX_H pixels, aligned to 16 bytes. */
void gfx_stream(const gfx_scene_t *scene, int x, int n, uint16_t *out);
