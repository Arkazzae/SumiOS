/* Large numbers at any size, drawn from outlines. From about 28 px up they look like the clock
 * fonts; below that gfx_text is sharper. */
#pragma once

#include "gfx/path.h"
#include "gfx/text.h"

typedef struct {
    gfx_fx_t size; /* Of the type. Digits are 0.73 of it high. */
    gfx_align_t align;
    bool steady; /* All digits equally wide, so that a running number does not shake. */
    gfx_ink_t ink;
} gfx_number_style_t;

/* Digits, . , : + - the minus and the degree sign, E and the space. Other characters are skipped.
 * `y` is the baseline. Returns the width. */
gfx_fx_t gfx_number(gfx_surface_t *s, gfx_fx_t x, gfx_fx_t y, const char *text,
                    const gfx_number_style_t *style);
gfx_fx_t gfx_number_width(const char *text, gfx_fx_t size, bool steady);
