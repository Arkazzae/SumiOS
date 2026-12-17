/* Helpers the screens share. */
#pragma once

#include <string.h>

#include "gfx/shape.h"
#include "ui/theme.h"

static inline int min(int a, int b)
{
    return a < b ? a : b;
}

static inline int max(int a, int b)
{
    return a > b ? a : b;
}

static inline gfx_ink_t level(unsigned v)
{
    return (gfx_ink_t){(uint16_t)v, 255};
}

/* Corners are continuous, positions in 1/256 px. */
static inline void box(gfx_surface_t *s, gfx_fx_t x, gfx_fx_t y, gfx_fx_t w, gfx_fx_t h, gfx_fx_t radius,
                       unsigned v)
{
    gfx_round(s, &(gfx_round_t){x, y, w, h, radius}, level(v));
}

/* One line that ends with an ellipsis past `width` px. NULL draws nothing. */
static inline int label(gfx_surface_t *s, int x, int y, const char *text, int width, const gfx_style_t *style)
{
    return text ? gfx_text_ellipsis(s, x, y, text, strlen(text), width, style) : 0;
}
