/* How fonts are stored. tools/font/make.py writes them, text.c reads them.
 *
 * A glyph is a bitmap with 16 levels of coverage, placed at whole pixels. A bitmap starts with
 * four bytes: width, height, and the left and top edges from the pen on the baseline, both signed.
 * The pixels follow row by row, as 4-bit codes, the low half of each byte first:
 *   1 to 14   one pixel at that level
 *   0 n       n < 8: n + 1 empty pixels, otherwise n - 7 full pixels
 *   15 n      n + 2 pixels the same as in the row above; above the first row they are empty
 * A run may continue on the next row. Each bitmap starts on a whole byte.
 *
 * Most accented letters are the bitmap of the plain letter and a separate accent. The two never
 * touch, so drawing one after the other gives the same pixels as the whole letter. */
#pragma once

#include "gfx/types.h"

enum { GFX_GLYPH_W_MAX = 64 };

typedef struct {
    uint16_t bitmap; /* Offset in data. */
    uint8_t advance;
    uint8_t mark;    /* 0, or 1 + index in marks. */
} gfx_glyph_t;

/* `count` code points from `first` are glyphs from `glyph` on. */
typedef struct {
    uint16_t first, count, glyph;
} gfx_range_t;

struct gfx_font {
    const uint8_t *data;
    const gfx_glyph_t *glyphs;
    const uint16_t *marks; /* Offsets of accent bitmaps in data. */
    const gfx_range_t *ranges;
    uint16_t range_count;
    uint16_t missing; /* The replacement box. */
};

/* The characters of every text font: ASCII, Latin-1, Latin Extended-A, the Romanian letters with a
 * comma below, and common punctuation. They share one table. */
extern const gfx_range_t gfx_latin_ranges[];
