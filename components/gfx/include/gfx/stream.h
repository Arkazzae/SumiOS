/* Combines the layers while a frame is being sent.
 *
 * The panel refreshes the picture column by column from the left, so frames are sent the same way
 * and the picture never tears. docs/rendering.md explains why. */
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
    uint8_t dim; /* From 0, as it is, to 64, black. */
} gfx_picture_t;

/* A picture of 16 colours across the top of the screen, darker where text lies on it. Each pixel
 * goes max(rows[y] * columns[x] / 256, floor[y]) / 256 of the way to black. Below it is black. */
typedef struct {
    const uint8_t *pixels;       /* GFX_W / 2 bytes a row, the even x in the low four bits. */
    const uint16_t *palette;     /* 16 colours, RGB565. */
    const uint8_t *rows, *floor; /* `h` of each. */
    const uint8_t *columns;      /* GFX_W. */
    int16_t h;                   /* At most GFX_H. */
} gfx_cover_t;

/* Everything an app draws, as RGB565, 8-bit indexed colour or GFX_WHITE4. GFX_W x GFX_ROWS
 * without padding, aligned to 16 bytes. What is in the last row does not matter. */
typedef struct {
    const uint16_t *rgb565;
    const uint8_t *indexed; /* Without a palette this holds GFX_WHITE4, two pixels per byte. */
    const uint16_t *palette;
} gfx_app_layer_t;

/* Square, indexed artwork scaled down over a solid tile. Each placement belongs to
 * the scene so the frame can be sent after the UI call returns. */
enum { GFX_SPRITE_SIDE = 56, GFX_SPRITE_COLORS = 64, GFX_SPRITES = 6 };

typedef struct {
    const uint8_t *pixels;
    uint16_t columns[GFX_SPRITE_SIDE]; /* Offsets of contiguous, possibly overlapping columns. */
    const uint16_t *palette;
    const uint8_t *alpha;
    uint8_t colors;
} gfx_sprite_image_t;

typedef struct {
    const gfx_sprite_image_t *image;
    int16_t x, y;
    uint16_t background;
    uint8_t size; /* 1 to GFX_SPRITE_SIDE. */
} gfx_sprite_t;

/* From back to front:
 *   app, or backdrop, or cover, or black
 *   pictures, then sprites
 *   dim: from 0, everything above as it is, to 64, black
 *   sheet: a black shape behind a dialog or a notification
 *   above: one picture on the sheet
 *   white: the system layer */
typedef struct {
    const gfx_app_layer_t *app;
    const gfx_backdrop_t *backdrop;
    const gfx_cover_t *cover;
    const gfx_picture_t *pictures;
    uint8_t picture_count;
    uint8_t dim;
    const gfx_round_t *sheet;
    const gfx_picture_t *above; /* Or NULL. */
    const uint8_t *white;       /* GFX_WHITE4, 240 x 135. NULL when the system shows nothing. */
    uint8_t sprite_count;
    uint8_t sprite_top; /* First visible row, below a fixed heading when tiles scroll. */
    gfx_sprite_t sprites[GFX_SPRITES];
} gfx_scene_t;

/* Writes `n` columns from `x`, each from top to bottom, in native byte order. The panel is set to
 * read the low byte first.
 *
 * `x` and `n` are multiples of 8, and `n` is at most GFX_STREAM_COLUMNS. `out` holds n * GFX_ROWS
 * pixels and is aligned to 16 bytes. Every column takes GFX_ROWS pixels, the last one is not
 * defined. */
void gfx_stream(const gfx_scene_t *scene, int x, int n, uint16_t *out);
