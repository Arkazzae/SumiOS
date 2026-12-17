#include "gfx/stream.h"

#include <string.h>

#include "backdrop.h"
#include "gfx/color.h"
#include "gfx/span.h"
#include "transpose.h"
#include "word.h"

/* Everything is combined in column order, directly in the transfer buffer. Only the app layer has to be
 * turned. A shape with continuous corners looks the same with its axes swapped, so a column of it is a
 * row of the turned shape. */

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
    for (int y = y0; y < y1; y++, in += p->image.stride) {
        uint8_t cover = coverage(&s, y);
        column[y] = cover == 255 ? *in : gfx_mix565(column[y], *in, cover);
    }
}

static void sheet_column(const gfx_round_t *shape, int x, uint16_t *column)
{
    gfx_span_t s;
    gfx_round_span(shape, x, &s);
    int y0 = s.x0 < 0 ? 0 : s.x0, y1 = s.x1 > GFX_H ? GFX_H : s.x1;
    for (int y = y0; y < y1; y++)
        column[y] = gfx_scale565(column[y], 64 - (coverage(&s, y) + 2u) / 4);
}

static void dim(uint16_t *p, int count, unsigned amount)
{
    if (amount >= 64) {
        memset(p, 0, (size_t)count * sizeof *p);
        return;
    }
    for (int i = 0; i < count; i++)
        p[i] = gfx_scale565(p[i], 64 - amount);
}

/* Eight pixels of the system layer share a word, and most words are empty. */
static void white(const uint8_t *layer, int x, int n, uint16_t *out, bool over_black)
{
    static const uint16_t grey[16] = {
        0x0000, 0x1082, 0x2104, 0x3186, 0x4208, 0x528a, 0x630c, 0x738e,
        0x8c71, 0x9cf3, 0xad75, 0xbdf7, 0xce79, 0xdefb, 0xef7d, 0xffff,
    };
    const uint8_t *row = layer + x / 2;
    for (int y = 0; y < GFX_H; y++, row += GFX_STRIDE_WHITE4(GFX_W)) {
        for (int i = 0; i < n; i += 8) {
            uint32_t word = *(const gfx_word_t *)(const void *)(row + i / 2);
            for (uint16_t *p = out + i * GFX_ROWS + y; word; word >>= 4, p += GFX_ROWS) {
                unsigned level = word & 15;
                if (over_black || level == 15)
                    *p = grey[level];
                else if (level)
                    *p = gfx_white565(*p, level);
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

    for (int k = 0; k < scene->picture_count; k++) {
        const gfx_picture_t *p = &scene->pictures[k];
        int x0 = p->x > x ? p->x : x, x1 = p->x + p->image.w;
        if (x1 > x + n)
            x1 = x + n;
        for (int i = x0; i < x1; i++)
            picture_column(p, i, out + (i - x) * GFX_ROWS);
        black = black && x0 >= x1;
    }
    if (scene->dim && !black)
        dim(out, n * GFX_ROWS, scene->dim);
    if (scene->sheet && !black) {
        gfx_round_t shape = turned(*scene->sheet);
        for (int i = 0; i < n; i++)
            sheet_column(&shape, x + i, out + i * GFX_ROWS);
    }
    if (scene->white)
        white(scene->white, x, n, out, black);
}
