#include "gfx/stream.h"

#include <string.h>

#include "backdrop.h"
#include "dim.h"
#include "gfx/color.h"
#include "gfx/span.h"
#include "transpose.h"
#include "white.h"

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
        out[GFX_H] = 0;
    }
}

/* Each channel by itself: in one multiplication the blue would carry into the red. */
static inline uint16_t darker(uint16_t p, unsigned keep)
{
    unsigned red = ((p >> 11) * keep + 128) >> 8, green = ((p >> 5 & 63) * keep + 128) >> 8,
             blue = ((p & 31) * keep + 128) >> 8;
    return (uint16_t)(red << 11 | green << 5 | blue);
}

static void cover(const gfx_cover_t *c, int x, int n, uint16_t *out)
{
    for (int i = 0; i < n; i++, out += GFX_ROWS) {
        unsigned column = c->columns[x + i], shift = (x + i) & 1 ? 4 : 0;
        const uint8_t *in = c->pixels + (x + i) / 2;
        for (int y = 0; y < c->h; y++, in += GFX_W / 2) {
            unsigned amount = c->rows[y] * column >> 8;
            amount = amount > c->floor[y] ? amount : c->floor[y];
            out[y] = darker(c->palette[*in >> shift & 15], 256 - amount);
        }
        memset(out + c->h, 0, (size_t)(GFX_ROWS - c->h) * sizeof *out);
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
    gfx_round_t shape = turned(
        (gfx_round_t){p->x * 256, p->y * 256, p->image.w * 256, p->image.h * 256, p->radius});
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

static void sheet_edge(const gfx_span_t *s, int y0, int y1, uint16_t *column)
{
    for (int y = y0; y < y1; y++) {
        unsigned keep = 64 - (coverage(s, y) + 2u) / 4;
        column[y] = gfx_scale565(column[y], keep);
    }
}

static inline int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void sheet_column(const gfx_round_t *shape, int x, uint16_t *column)
{
    gfx_span_t s;
    gfx_round_span(shape, x, &s);
    int y0 = clamp(s.x0, 0, GFX_H), y1 = clamp(s.x1, y0, GFX_H);
    int solid0 = y1, solid1 = y1;
    if (s.fill == 255) {
        solid0 = clamp(s.solid0, y0, y1);
        solid1 = clamp(s.solid1, solid0, y1);
    }
    sheet_edge(&s, y0, solid0, column);
    memset(column + solid0, 0, (size_t)(solid1 - solid0) * sizeof *column);
    sheet_edge(&s, solid1, y1, column);
}

/* Blend the palette with the tile once per strip. Interpolate the resulting
 * opaque pixels so that transparent edges stay smooth as a tile moves. */
static void sprite(const gfx_sprite_t *p, int first, int x, int n, uint16_t *out, bool backdrop)
{
    int left = clamp(p->x, x, x + n), right = clamp(p->x + p->size, x, x + n);
    int top = clamp(p->y, first, GFX_H), bottom = clamp(p->y + p->size, 0, GFX_H);
    if (left >= right || top >= bottom)
        return;

    const gfx_sprite_image_t *image = p->image;
    /* A full-size illustration can sit directly on a multicolour backdrop. Keep the
     * transparent pixels of its palette clear rather than filling a square behind it. */
    if (backdrop && p->size == GFX_SPRITE_SIDE) {
        for (int i = left; i < right; ++i) {
            const uint8_t *src = image->pixels + image->columns[i - p->x];
            uint16_t *dest = out + (i - x) * GFX_ROWS;
            for (int y = top; y < bottom; ++y) {
                unsigned k = src[y - p->y];
                uint8_t alpha = image->alpha[k];
                if (alpha)
                    dest[y] = alpha == 255 ? image->palette[k]
                                           : gfx_mix565(dest[y], image->palette[k], alpha);
            }
        }
        return;
    }
    uint16_t colors[GFX_SPRITE_COLORS];
    for (int i = 0; i < image->colors; i++) {
        uint8_t alpha = image->alpha[i];
        uint16_t color = image->palette[i];
        colors[i] = alpha == 255 ? color : gfx_mix565(p->background, color, alpha);
    }
    /* Map pixel centres in 8.8 fixed point. At full size read one sample only. */
    int step = GFX_FX(GFX_SPRITE_SIDE) / p->size;
    int start = (step - 256) / 2;
    for (int i = left; i < right; i++) {
        int u = start + (i - p->x) * step;
        const uint8_t *a = image->pixels + image->columns[u >> 8];
        uint16_t *dest = out + (i - x) * GFX_ROWS;
        if (p->size == GFX_SPRITE_SIDE) {
            for (int y = top; y < bottom; y++)
                dest[y] = colors[a[y - p->y]];
            continue;
        }
        const uint8_t *b = image->pixels + image->columns[(u >> 8) + 1];
        int v = start + (top - p->y) * step;
        /* Repeated columns share an offset. Only vertical interpolation is needed there. */
        if (a == b || !(u & 255)) {
            for (int y = top; y < bottom; y++, v += step) {
                int j = v >> 8;
                dest[y] = gfx_mix565(colors[a[j]], colors[a[j + 1]], (uint8_t)v);
            }
            continue;
        }
        for (int y = top; y < bottom; y++, v += step) {
            int j = v >> 8;
            uint16_t l = gfx_mix565(colors[a[j]], colors[a[j + 1]], (uint8_t)v);
            uint16_t r = gfx_mix565(colors[b[j]], colors[b[j + 1]], (uint8_t)v);
            dest[y] = gfx_mix565(l, r, (uint8_t)u);
        }
    }
}

void gfx_stream(const gfx_scene_t *scene, int x, int n, uint16_t *out)
{
    const gfx_app_layer_t *app = scene->app;
    bool black = false;
    if (app && app->rgb565) {
        gfx_transpose(app->rgb565 + x, n, out);
    } else if (app && !app->palette) {
        memset(out, 0, (size_t)n * GFX_ROWS * sizeof *out);
        gfx_white(app->indexed, x, n, out);
    } else if (app) {
        expand_palette(app, x, n, out);
    } else if (scene->backdrop) {
        gfx_backdrop(scene->backdrop, x, n, out);
    } else if (scene->cover) {
        cover(scene->cover, x, n, out);
    } else {
        memset(out, 0, (size_t)n * GFX_ROWS * sizeof *out);
        black = true;
    }

    if (pictures(scene->pictures, scene->picture_count, x, n, out))
        black = false;
    for (int i = 0; i < scene->sprite_count; i++) {
        sprite(&scene->sprites[i], scene->sprite_top, x, n, out, scene->backdrop != NULL);
        black = false;
    }
    /* A group of columns is aligned and whole, including the hidden row. Dim it in one pass
     * before the sheet, whose fractional edges take a second, separate rounding. */
    _Static_assert(8 * GFX_ROWS % 16 == 0, "eight columns are whole groups of 16 pixels");
    if (scene->dim && !black)
        gfx_dim(out, (unsigned)n * GFX_ROWS / 16, scene->dim >= 64 ? 0 : 64u - scene->dim);
    if (scene->sheet && !black) {
        gfx_round_t shape = turned(*scene->sheet);
        for (int i = 0; i < n; i++)
            sheet_column(&shape, x + i, out + i * GFX_ROWS);
    }
    if (scene->above)
        pictures(scene->above, 1, x, n, out);
    if (scene->white)
        gfx_white(scene->white, x, n, out);
}
