#include "gfx/number.h"

#include <string.h>

#include "gfx/digits.h"

enum {
    EM = 280,
    BASELINE = 212,
    TRACK = 123, /* 3%, already taken off every advance. */
    MINUS = 0x2212,
};

/* The next character that can be drawn, and its place: `pad` is what a steady digit gets on each
 * side to be as wide as the widest one, the 0 to 9 being the first ten of the table. */
static const gfx_digit_t *next(const char **text, const char *end, bool steady, int *pad)
{
    while (*text < end) {
        uint32_t c = gfx_utf8(text, end);
        if (c == '-')
            c = MINUS;
        for (int i = 0; i < GFX_DIGITS; i++) {
            if (gfx_digits[i].character != c)
                continue;
            *pad = 0;
            for (int k = 0; steady && i < 10 && k < 10; k++) {
                int half = (gfx_digits[k].advance - gfx_digits[i].advance) / 2;
                *pad = half > *pad ? half : *pad;
            }
            return &gfx_digits[i];
        }
    }
    return NULL;
}

static gfx_fx_t part(gfx_fx_t size, int amount)
{
    return (gfx_fx_t)((int64_t)size * amount / 4096);
}

gfx_fx_t gfx_number_width(const char *text, gfx_fx_t size, bool steady)
{
    const char *end = text + strlen(text);
    int width = 0, pad;
    for (const gfx_digit_t *d; (d = next(&text, end, steady, &pad));)
        width += d->advance + 2 * pad;
    return width ? part(size, width + TRACK) : 0;
}

gfx_fx_t gfx_number(gfx_surface_t *s, gfx_fx_t x, gfx_fx_t y, const char *text,
                    const gfx_number_style_t *style)
{
    const char *end = text + strlen(text);
    gfx_fx_t size = style->size, square = (gfx_fx_t)((int64_t)size * 256 / EM);
    gfx_fx_t width = gfx_number_width(text, size, style->steady);
    if (style->align != GFX_LEFT)
        x -= style->align == GFX_RIGHT ? width : width / 2;
    y += square / 2 - part(size, BASELINE * 4096 / EM);
    int pen = 0, pad;
    for (const gfx_digit_t *d; (d = next(&text, end, style->steady, &pad));
         pen += d->advance + 2 * pad) {
        gfx_fx_t left = x + part(size, pen + pad + d->left);
        gfx_icon(s, &d->outline, left + square / 2, y, square, style->ink);
    }
    return width;
}
