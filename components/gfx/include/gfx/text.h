/* Text. Glyphs are pictures made in advance for each size, placed at whole pixels. */
#pragma once

#include "gfx/surface.h"

typedef struct gfx_font gfx_font_t; /* Defined in font.h, made by tools/font. */

typedef enum { GFX_LEFT, GFX_CENTER, GFX_RIGHT } gfx_align_t;

typedef struct {
    const gfx_font_t *font;
    gfx_align_t align;
    int8_t track; /* Added after every character, in 1/16 px. */
    gfx_ink_t ink;
} gfx_style_t;

/* Reads one character and moves `*s` past it. Broken UTF-8 gives U+FFFD and moves one byte.
 * Returns 0 at `end`. */
uint32_t gfx_utf8(const char **s, const char *end);

/* Advance width in pixels. Characters without a glyph use the font's replacement box. */
int gfx_text_width(const gfx_font_t *font, const char *text, size_t len, int track);

/* How many bytes of the text fit in `width` pixels. Never splits a character. */
size_t gfx_text_fit(const gfx_font_t *font, const char *text, size_t len, int track, int width);

/* `y` is the baseline. Returns the advance width. */
int gfx_text(gfx_surface_t *s, int x, int y, const char *text, size_t len, const gfx_style_t *style);

/* As gfx_text, but ends with an ellipsis when the text is wider than `width`. */
int gfx_text_ellipsis(gfx_surface_t *s, int x, int y, const char *text, size_t len, int width, const gfx_style_t *style);
