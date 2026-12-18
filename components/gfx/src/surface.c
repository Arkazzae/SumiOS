#include "gfx/surface.h"

#include <string.h>

#include "gfx/color.h"
#include "rows.h"
#include "word.h"

static inline int min(int a, int b)
{
    return a < b ? a : b;
}

static inline int max(int a, int b)
{
    return a > b ? a : b;
}

void gfx_surface_init(gfx_surface_t *s, void *pixels, int w, int h, gfx_format_t format)
{
    *s = (gfx_surface_t){
        .pixels = pixels,
        .w = (int16_t)w,
        .h = (int16_t)h,
        .stride = (uint16_t)(format == GFX_WHITE4 ? GFX_STRIDE_WHITE4(w) : GFX_STRIDE_RGB565(w)),
        .format = format,
        .clip = {0, 0, (int16_t)w, (int16_t)h},
        .dirty_x0 = 0,
        .dirty_x1 = (int16_t)w,
    };
}

void gfx_surface_clip(gfx_surface_t *s, const gfx_rect_t *r)
{
    int x0 = 0, y0 = 0, x1 = s->w, y1 = s->h;
    if (r) {
        x0 = max(x0, r->x);
        y0 = max(y0, r->y);
        x1 = min(x1, r->x + r->w);
        y1 = min(y1, r->y + r->h);
    }
    s->clip = (gfx_rect_t){(int16_t)x0, (int16_t)y0, (int16_t)max(0, x1 - x0), (int16_t)max(0, y1 - y0)};
}

void gfx_surface_clean(gfx_surface_t *s)
{
    s->dirty_x0 = s->w;
    s->dirty_x1 = 0;
}

static void touch(gfx_surface_t *s, int x0, int x1)
{
    s->dirty_x0 = (int16_t)min(s->dirty_x0, x0);
    s->dirty_x1 = (int16_t)max(s->dirty_x1, x1);
}

void gfx_surface_dirty(gfx_surface_t *s, int x0, int x1)
{
    x0 = max(x0, 0);
    x1 = min(x1, s->w);
    if (x0 < x1)
        touch(s, x0, x1);
}

/* What draws a row is a part of both gfx_blend_row and gfx_blend_rows: a call for every row costs
 * more than the second copy. */
#define ROW __attribute__((always_inline))

ROW static inline void fill_white4(uint8_t *row, int x, int n, unsigned level)
{
    if (x & 1) {
        row[x >> 1] = (uint8_t)((row[x >> 1] & 0x0f) | level << 4);
        x++;
        n--;
    }
    memset(row + (x >> 1), (int)(level * 0x11), (size_t)(n >> 1));
    if (n & 1) {
        x += n - 1;
        row[x >> 1] = (uint8_t)((row[x >> 1] & 0xf0) | level);
    }
}

ROW static inline void fill_rgb565(uint16_t *p, int n, uint16_t color)
{
    if (n > 0 && ((uintptr_t)p & 2)) {
        *p++ = color;
        n--;
    }
    uint32_t pair = color | (uint32_t)color << 16;
    for (; n >= 8; n -= 8, p += 8) {
        gfx_word_t *w = (gfx_word_t *)(void *)p;
        w[0] = pair;
        w[1] = pair;
        w[2] = pair;
        w[3] = pair;
    }
    for (; n >= 2; n -= 2, p += 2)
        *(gfx_word_t *)(void *)p = pair;
    if (n)
        *p = color;
}

/* Levels are rounded, so full coverage gives exactly the level of the ink. */
static inline unsigned mix_level(unsigned old, unsigned value, unsigned a)
{
    return gfx_div255(old * (255 - a) + value * a + 127);
}

/* Every pixel under the same weight: each of the 16 levels has one result, in `to`. */
ROW static inline void tint_white4(uint8_t *row, int x, int n, const uint8_t *to)
{
    uint8_t *p = row + (x >> 1);
    if (x & 1) {
        *p = (uint8_t)((*p & 0x0f) | to[*p >> 4] << 4);
        p++;
        n--;
    }
    for (uint8_t *end = p + (n >> 1); p < end; p++)
        *p = (uint8_t)(to[*p & 15] | to[*p >> 4] << 4);
    if (n & 1)
        *p = (uint8_t)((*p & 0xf0) | to[*p & 15]);
}

ROW static inline void blend_white4(uint8_t *row, int x, int n, const uint8_t *cover, gfx_ink_t ink)
{
    for (int i = 0; i < n; i++, x++) {
        unsigned a = cover[i];
        if (!a)
            continue;
        a = gfx_div255(a * ink.alpha + 127);
        unsigned shift = (x & 1) * 4;
        uint8_t *byte = row + (x >> 1);
        unsigned level = mix_level(*byte >> shift & 15, ink.value, a);
        *byte = (uint8_t)((*byte & 0xf0 >> shift) | level << shift);
    }
}

ROW static inline void blend_rgb565(uint16_t *p, int n, const uint8_t *cover, gfx_ink_t ink)
{
    for (int i = 0; i < n; i++) {
        unsigned a = cover ? cover[i] : 255;
        if (!a)
            continue;
        a = gfx_div255(a * ink.alpha + 127);
        p[i] = a == 255 ? ink.value : gfx_mix565(p[i], ink.value, (uint8_t)a);
    }
}

#if defined(__XTENSA__) && !defined(SUMI_PORTABLE_REFERENCE)
void gfx_fill16(void *p, unsigned count, uint16_t value);
#endif

void gfx_clear(gfx_surface_t *s, uint16_t value)
{
#if defined(__XTENSA__) && !defined(SUMI_PORTABLE_REFERENCE)
    /* A full-width clip is contiguous only if there are no spare pixels or nibbles. */
    const gfx_rect_t *c = &s->clip;
    bool white = s->format == GFX_WHITE4;
    if (c->x == 0 && c->w > 0 && c->h > 0 &&
        (white ? c->w == s->stride * 2 : c->w * 2 == s->stride)) {
        uint8_t *p = (uint8_t *)s->pixels + (size_t)c->y * s->stride;
        unsigned bytes = (unsigned)c->h * s->stride;
        if (bytes >= 16 && !(((uintptr_t)p | bytes) & 1)) {
            touch(s, 0, c->w);
            gfx_fill16(p, bytes / 2, white ? (value & 15u) * 0x1111u : value);
            return;
        }
    }
#endif
    gfx_blend_rows(s, s->clip.x, s->clip.y, s->clip.w, s->clip.h, NULL, (gfx_ink_t){value, 255});
}

/* Rows y0 to y1, which are inside the clip. Inlined in both callers, so that a single row pays
 * nothing for the loop. */
ROW static inline void blend(gfx_surface_t *s, int x, int n, int y0, int y1, const uint8_t *cover,
                             gfx_ink_t ink)
{
    const gfx_rect_t *c = &s->clip;
    if (!ink.alpha)
        return;
    int x0 = max(x, c->x), x1 = min(x + n, c->x + c->w);
    if (x0 >= x1)
        return;
    if (cover)
        cover += x0 - x;
    n = x1 - x0;
    touch(s, x0, x1);

    uint8_t *row = (uint8_t *)s->pixels + (size_t)y0 * s->stride;
    bool solid = !cover && ink.alpha == 255;
    if (s->format == GFX_WHITE4) {
        /* A column of one pixel has the same weight on every row. */
        if (cover && n == 1 && y1 - y0 > 1) {
            ink.alpha = (uint8_t)gfx_div255(*cover * ink.alpha + 127u);
            cover = NULL;
        }
        uint8_t to[16];
        if (!solid && !cover)
            for (unsigned i = 0; i < 16; i++)
                to[i] = (uint8_t)mix_level(i, ink.value, ink.alpha);
        for (int y = y0; y < y1; y++, row += s->stride) {
            if (solid)
                fill_white4(row, x0, n, ink.value & 15u);
            else if (!cover)
                tint_white4(row, x0, n, to);
            else
                blend_white4(row, x0, n, cover, ink);
        }
    } else {
        for (int y = y0; y < y1; y++, row += s->stride) {
            uint16_t *p = (uint16_t *)(void *)row + x0;
            if (solid)
                fill_rgb565(p, n, ink.value);
            else
                blend_rgb565(p, n, cover, ink);
        }
    }
}

void gfx_blend_row(gfx_surface_t *s, int x, int y, int n, const uint8_t *cover, gfx_ink_t ink)
{
    const gfx_rect_t *c = &s->clip;
    if (y >= c->y && y < c->y + c->h)
        blend(s, x, n, y, y + 1, cover, ink);
}

void gfx_blend_rows(gfx_surface_t *s, int x, int y, int n, int rows, const uint8_t *cover,
                    gfx_ink_t ink)
{
    const gfx_rect_t *c = &s->clip;
    int64_t end = (int64_t)y + rows;
    int y0 = max(y, c->y), y1 = end < c->y + c->h ? (int)end : c->y + c->h;
    if (y0 < y1)
        blend(s, x, n, y0, y1, cover, ink);
}
