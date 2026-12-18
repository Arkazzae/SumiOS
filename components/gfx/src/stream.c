#include "gfx/stream.h"

#include <string.h>

#include "backdrop.h"
#include "gfx/color.h"
#include "gfx/span.h"
#include "transpose.h"
#include "word.h"

/* Everything is combined in column order, directly in the transfer buffer. Only the app layer has
 * to be turned. A shape with continuous corners looks the same with its axes swapped, so a column
 * of it is a row of the turned shape. */

static gfx_round_t turned(gfx_round_t r)
{
    return (gfx_round_t){r.y, r.x, r.h, r.w, r.radius};
}

static void expand_palette(const gfx_app_layer_t *app, int x, int n, uint16_t *out)
{
    for (int i = 0; i < n; i++, out += GFX_ROWS) {
        const uint8_t *in = app->indexed + x + i;
        for (int y = 0; y < GFX_H; y++, in += GFX_W)
            out[y] = app->palette[*in];
    }
}

static inline uint8_t coverage(const gfx_span_t *s, int y)
{
    if (y < s->solid0)
        return s->left[y - s->x0];
    return y < s->solid1 ? s->fill : s->right[y - s->solid1];
}

static void picture_column(const gfx_picture_t *p, int x, uint16_t *column)
{
    gfx_span_t s;
    gfx_round_t shape = turned((gfx_round_t){p->x * 256, p->y * 256, p->image.w * 256,
                                             p->image.h * 256, p->radius});
    gfx_round_span(&shape, x, &s);
    const uint16_t *in = p->image.pixels + (x - p->x);
    int y0 = s.x0 < 0 ? 0 : s.x0, y1 = s.x1 > GFX_H ? GFX_H : s.x1;
    in += (y0 - p->y) * p->image.stride;
    if (p->dim) { /* A loop of its own, so that a picture as it is costs nothing more. */
        unsigned keep = p->dim >= 64 ? 0 : 64u - p->dim;
        for (int y = y0; y < y1; y++, in += p->image.stride) {
            uint8_t cover = coverage(&s, y);
            uint16_t c = gfx_scale565(*in, keep);
            column[y] = cover == 255 ? c : gfx_mix565(column[y], c, cover);
        }
        return;
    }
    for (int y = y0; y < y1; y++, in += p->image.stride) {
        uint8_t cover = coverage(&s, y);
        column[y] = cover == 255 ? *in : gfx_mix565(column[y], *in, cover);
    }
}

/* Returns whether any column was drawn. */
static bool pictures(const gfx_picture_t *p, int count, int x, int n, uint16_t *out)
{
    bool drawn = false;
    for (; count > 0; count--, p++) {
        int x0 = p->x > x ? p->x : x, x1 = p->x + p->image.w;
        if (x1 > x + n)
            x1 = x + n;
        for (int i = x0; i < x1; i++)
            picture_column(p, i, out + (i - x) * GFX_ROWS);
        drawn = drawn || x0 < x1;
    }
    return drawn;
}

static inline uint16_t dimmed(uint16_t p, unsigned amount)
{
    return amount >= 64 ? 0 : gfx_scale565(p, 64 - amount);
}

/* gfx_scale565 for the two pixels of a word. Every channel of both pixels has 16 bits of room, so
 * three multiplications serve two pixels instead of four. */
static inline uint32_t scale_two(uint32_t v, unsigned w)
{
    uint32_t blue = (v & 0x001f001f) * w >> 6 & 0x001f001f;
    uint32_t green = (v >> 5 & 0x003f003f) * w >> 6 & 0x003f003f;
    uint32_t red = (v >> 11 & 0x001f001f) * w >> 6 & 0x001f001f;
    return blue | green << 5 | red << 11;
}

static void dim(uint16_t *p, int count, unsigned amount)
{
    if (amount >= 64) {
        memset(p, 0, (size_t)count * sizeof *p);
        return;
    }
    unsigned keep = 64 - amount;
    if (count > 0 && (uintptr_t)p & 2) {
        *p = gfx_scale565(*p, keep);
        p++;
        count--;
    }
    gfx_word_t *two = (gfx_word_t *)(void *)p;
    for (int i = 0; i < count / 2; i++)
        two[i] = scale_two(two[i], keep);
    if (count & 1)
        p[count - 1] = gfx_scale565(p[count - 1], keep);
}

static void sheet_edge(const gfx_span_t *s, int y0, int y1, uint16_t *column, unsigned amount)
{
    for (int y = y0; y < y1; y++) {
        unsigned keep = 64 - (coverage(s, y) + 2u) / 4;
        column[y] = keep ? gfx_scale565(dimmed(column[y], amount), keep) : 0;
    }
}

static inline int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

/* Where the sheet covers a pixel fully it is black, so the pixel is not dimmed first. */
static void sheet_column(const gfx_round_t *shape, int x, uint16_t *column, unsigned amount)
{
    gfx_span_t s;
    gfx_round_span(shape, x, &s);
    int y0 = clamp(s.x0, 0, GFX_H), y1 = clamp(s.x1, y0, GFX_H);
    int solid0 = y1, solid1 = y1;
    if (s.fill == 255) {
        solid0 = clamp(s.solid0, y0, y1);
        solid1 = clamp(s.solid1, solid0, y1);
    }
    if (amount) {
        dim(column, y0, amount);
        dim(column + y1, GFX_H - y1, amount);
    }
    sheet_edge(&s, y0, solid0, column, amount);
    memset(column + solid0, 0, (size_t)(solid1 - solid0) * sizeof *column);
    sheet_edge(&s, solid1, y1, column, amount);
}

static inline uint16_t white_over(uint16_t p, unsigned level)
{
    return level == 15 ? 0xffff : level ? gfx_white565(p, level) : p;
}

/* Eight pixels of the system layer share a word, and most words are empty. Two rows are done at
 * once, so that each store fills two pixels of a column. The row after the last one is left
 * alone or set to black. Most white lies on black, on a sheet or on a screen without an app, and
 * white over black is one of the sixteen greys. */
static void white(const uint8_t *layer, int x, int n, uint16_t *out)
{
    static const uint16_t grey[16] = {
        0x0000, 0x1082, 0x2104, 0x3186, 0x4208, 0x528a, 0x630c, 0x738e,
        0x8c71, 0x9cf3, 0xad75, 0xbdf7, 0xce79, 0xdefb, 0xef7d, 0xffff,
    };
    enum { STRIDE = GFX_STRIDE_WHITE4(GFX_W) };
    const uint8_t *row = layer + x / 2;
    for (int y = 0; y < GFX_H; y += 2, row += 2 * STRIDE) {
        for (int i = 0; i < n; i += 8) {
            uint32_t top = *(const gfx_word_t *)(const void *)(row + i / 2);
            uint32_t bottom = 0;
            if (y + 1 < GFX_H)
                bottom = *(const gfx_word_t *)(const void *)(row + STRIDE + i / 2);
            gfx_word_t *p = (gfx_word_t *)(void *)(out + i * GFX_ROWS + y);
            for (; top | bottom; top >>= 4, bottom >>= 4, p += GFX_ROWS / 2) {
                unsigned a = top & 15, b = bottom & 15;
                uint32_t v = *p;
                if (!v) {
                    *p = grey[a] | (uint32_t)grey[b] << 16;
                } else if ((a & b) == 15) {
                    *p = 0xffffffff;
                } else if (a | b) {
                    *p = white_over((uint16_t)v, a) |
                         (uint32_t)white_over((uint16_t)(v >> 16), b) << 16;
                }
            }
        }
    }
}

void gfx_stream(const gfx_scene_t *scene, int x, int n, uint16_t *out)
{
    const gfx_app_layer_t *app = scene->app;
    bool black = false;
    if (app && app->rgb565) {
        gfx_transpose(app->rgb565 + x, n, out);
    } else if (app) {
        expand_palette(app, x, n, out);
    } else if (scene->backdrop) {
        gfx_backdrop(scene->backdrop, x, n, out);
    } else {
        memset(out, 0, (size_t)n * GFX_ROWS * sizeof *out);
        black = true;
    }

    if (pictures(scene->pictures, scene->picture_count, x, n, out))
        black = false;
    if (scene->sheet && !black) {
        gfx_round_t shape = turned(*scene->sheet);
        for (int i = 0; i < n; i++)
            sheet_column(&shape, x + i, out + i * GFX_ROWS, scene->dim);
    } else if (scene->dim && !black) {
        dim(out, n * GFX_ROWS, scene->dim);
    }
    if (scene->above)
        pictures(scene->above, 1, x, n, out);
    if (scene->white)
        white(scene->white, x, n, out);
}
