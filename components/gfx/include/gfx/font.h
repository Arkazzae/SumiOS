/* How fonts are stored. tools/font/make.py writes them, text.c reads them.
 *
 * A glyph is a bitmap with 16 levels of coverage, placed at whole pixels. A bitmap starts with
 * four bytes: width, height, and the left and top edges from the pen on the baseline, both signed.
 * The rows follow, each (width + 1) / 2 bytes with two pixels per byte, the left one in the low
 * half, as on GFX_WHITE4. Rows are read four bytes at a time from any byte, so the data of a font
 * ends with 4 spare bytes.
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
 * comma below, Cyrillic, and common punctuation. They share one table. */
extern const gfx_range_t gfx_latin_ranges[];
