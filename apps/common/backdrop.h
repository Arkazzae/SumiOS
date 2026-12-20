#pragma once
#include "backdrop_types.h"

/* Colour interpolation from SumiOS Radio 1.1.0, shared by Music and Nami.
 * The brightness here varies by view. */

/* --- The background, as the system draws it: a quadratic B-spline through 5 x 3 colours,
 * dithered by a 4 x 4 pattern. Colours are steps of the panel with 24 bits of fraction. --- */

enum { FRACTION = 24 };

#define SCALE(a, num, den) ((int32_t)(((int64_t)(a) * (((int64_t)(num) << 32) / (den))) >> 32))

typedef struct {
    int32_t value, step, bend;
} curve_t;

static void across(const backdrop_t *b, int x, int dim, int32_t control[3][3])
{
    int g = 2 * x + 61, k = g / 120;
    g -= k * 120;
    int w0 = (120 - g) * (120 - g), w2 = g * g, w1 = 28800 - w0 - w2;
    int left = k ? k - 1 : 0, right = k < 4 ? k + 1 : 4;
    for (int row = 0; row < 3; row++) {
        const uint8_t (*c)[3] = b->rgb[row];
        for (int i = 0; i < 3; i++) {
            int64_t sum = c[left][i] * w0 + c[k][i] * w1 + c[right][i] * w2;
            int64_t scale = ((int64_t)(i == 1 ? 63 : 31) << (FRACTION + 16)) / (28800 * 255);
            control[row][i] = (int32_t)((sum * scale >> 16) * dim >> 6);
        }
    }
}

/* At g, where a step of one pixel down is 4. */
static curve_t curve(int32_t a, int32_t b, int32_t c, int g)
{
    int32_t slope = b - a, bend = a - 2 * b + c, bend_step = SCALE(bend, 16, 145800);
    return (curve_t){
        .value = (a + b) / 2 + SCALE(slope, 1, 270) * g +
                 (int32_t)((int64_t)SCALE(bend, 256, 145800) * (g * g) >> 8),
        .step = SCALE(slope, 4, 270) + (int32_t)((int64_t)SCALE(bend, 256 * 8, 145800) * g >> 8) +
                bend_step,
        .bend = 2 * bend_step,
    };
}

/* Start partway down the same rounded curve as a full redraw. */
static curve_t advance(curve_t c, int rows)
{
    c.value += rows * c.step + rows * (rows - 1) / 2 * c.bend;
    c.step += rows * c.bend;
    return c;
}

static void column(int32_t control[3][3], const uint32_t threshold[4], uint16_t *out, int y0,
                   int y1)
{
    static const struct {
        uint8_t y0, y1, g, a, b, c;
    } parts[3] = {{0, 34, 137, 0, 0, 1}, {34, 101, 3, 0, 1, 2}, {101, GFX_ROWS, 1, 1, 2, 2}};
    for (int s = 0; s < 3; s++) {
        int from = y0 > parts[s].y0 ? y0 : parts[s].y0, to = y1 < parts[s].y1 ? y1 : parts[s].y1;
        if (from >= to)
            continue;
        const int32_t *a = control[parts[s].a], *b = control[parts[s].b], *c = control[parts[s].c];
        int g = parts[s].g, skip = from - parts[s].y0;
        curve_t red = advance(curve(a[0], b[0], c[0], g), skip);
        curve_t green = advance(curve(a[1], b[1], c[1], g), skip);
        curve_t blue = advance(curve(a[2], b[2], c[2], g), skip);
        for (int y = from; y < to; y++) {
            uint32_t t = threshold[y & 3];
            out[y * GFX_W] = (uint16_t)(((uint32_t)red.value + t) >> (FRACTION - 11) & 0xf800) |
                             (uint16_t)(((uint32_t)green.value + t) >> (FRACTION - 5) & 0x07e0) |
                             (uint16_t)(((uint32_t)blue.value + t) >> FRACTION);
            red.value += red.step;
            red.step += red.bend;
            green.value += green.step;
            green.step += green.bend;
            blue.value += blue.step;
            blue.step += blue.bend;
        }
    }
}

/* Rows y0 to y1 of the whole width. */
static void backdrop(gfx_surface_t *s, const backdrop_t *b, int level, int y0, int y1)
{
    static const uint8_t order[4][4] = {
        {0, 12, 3, 15}, {8, 4, 11, 7}, {2, 14, 1, 13}, {10, 6, 9, 5}};
    for (int x = 0; x < GFX_W; x++) {
        int32_t control[3][3];
        uint32_t threshold[4];
        across(b, x, level, control);
        for (int y = 0; y < 4; y++)
            threshold[y] = (uint32_t)(2 * order[x & 3][y] + 1) << (FRACTION - 5);
        column(control, threshold, (uint16_t *)s->pixels + x, y0, y1);
    }
    gfx_surface_dirty(s, 0, GFX_W);
}
