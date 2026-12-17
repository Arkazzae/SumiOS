/* Sizes, coordinates and pixel formats shared by the whole renderer. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { GFX_W = 240, GFX_H = 135 };

/* Rows in memory for the app layer and the transfer buffers. One more than the screen has, because the
 * vector instructions work in blocks of 8 x 8 and need every column to start at a multiple of 16 bytes.
 * The last row is never visible. */
enum { GFX_ROWS = 136 };

/* Coordinate with 8 fractional bits. Springs move things by less than a pixel. */
typedef int32_t gfx_fx_t;
#define GFX_FX(v) ((gfx_fx_t)((v) * 256))

/* Whole pixels. Empty when w or h is not positive. */
typedef struct {
    int16_t x, y, w, h;
} gfx_rect_t;

/* Rectangle with continuous corners, in fractions of a pixel. */
typedef struct {
    gfx_fx_t x, y, w, h;
    gfx_fx_t radius;
} gfx_round_t;

typedef enum {
    GFX_WHITE4, /* How much white, 0 to 15. Two pixels per byte, the even x in the low nibble. */
    GFX_RGB565, /* Native byte order. */
} gfx_format_t;
