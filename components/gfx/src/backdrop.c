#include "backdrop.h"

/* A quadratic B-spline through 5 x 3 colours. Within a segment, with t running from 0 to 1 between three
 * neighbouring colours a, b and c:
 *
 *     (a + b) / 2 + t (b - a) + t² (a - 2b + c) / 2
 *
 * The first and the last colour are repeated outside the grid.
 *
 * Across, a segment is 60 pixels, and t = g / 120 with whole g. Down, it is 67.5 pixels, and t = g / 270.
 * Colours are kept in steps of the panel with 24 bits of fraction, so the sums below do not drift. */

enum { FRACTION = 24 };

/* a * num / den, for constants. */
#define SCALE(a, num, den) ((int32_t)(((int64_t)(a) * (((int64_t)(num) << 32) / (den))) >> 32))

typedef struct {
    int32_t value, step, bend;
} curve_t;

/* The three control colours of a column, from top to bottom. */
static void mix_across(const gfx_backdrop_t *b, int x, int32_t control[3][3])
{
    int g = 2 * x + 61, k = 0;
    while (g >= 120) {
        g -= 120;
        k++;
    }
    int w0 = (120 - g) * (120 - g), w2 = g * g, w1 = 28800 - w0 - w2;
    int left = k ? k - 1 : 0, right = k < 4 ? k + 1 : 4;
    for (int row = 0; row < 3; row++) {
        const uint8_t(*c)[3] = b->rgb[row];
        for (int i = 0; i < 3; i++) {
            int64_t sum = c[left][i] * w0 + c[k][i] * w1 + c[right][i] * w2;
            int64_t scale = ((int64_t)(i == 1 ? 63 : 31) << (FRACTION + 16)) / (28800 * 255);
            control[row][i] = (int32_t)(sum * scale >> 16);
        }
    }
}

/* Steps of one pixel down are steps of 4 in g. */
static curve_t curve(int32_t a, int32_t b, int32_t c, int g)
{
    int32_t slope = b - a, bend = a - 2 * b + c;
    int32_t bend_step = SCALE(bend, 16, 145800);
    return (curve_t){
        .value = (a + b) / 2 + SCALE(slope, 1, 270) * g + (int32_t)((int64_t)SCALE(bend, 256, 145800) * (g * g) >> 8),
        .step = SCALE(slope, 4, 270) + (int32_t)((int64_t)SCALE(bend, 256 * 8, 145800) * g >> 8) + bend_step,
        .bend = 2 * bend_step,
    };
}

static inline void advance(curve_t *c)
{
    c->value += c->step;
    c->step += c->bend;
}

static void column(int32_t control[3][3], const int32_t threshold[4], uint16_t *out)
{
    static const struct {
        uint8_t y0, y1, g, a, b, c;
    } segments[3] = {{0, 34, 137, 0, 0, 1}, {34, 101, 3, 0, 1, 2}, {101, GFX_H, 1, 1, 2, 2}};

    for (int s = 0; s < 3; s++) {
        const int32_t *a = control[segments[s].a], *b = control[segments[s].b], *c = control[segments[s].c];
        curve_t red = curve(a[0], b[0], c[0], segments[s].g);
        curve_t green = curve(a[1], b[1], c[1], segments[s].g);
        curve_t blue = curve(a[2], b[2], c[2], segments[s].g);
        for (int y = segments[s].y0; y < segments[s].y1; y++) {
            uint32_t t = (uint32_t)threshold[y & 3];
            out[y] = (uint16_t)((red.value + t) >> (FRACTION - 11) & 0xf800);
            out[y] |= (uint16_t)((green.value + t) >> (FRACTION - 5) & 0x07e0);
            out[y] |= (uint16_t)((blue.value + t) >> FRACTION);
            advance(&red);
            advance(&green);
            advance(&blue);
        }
    }
}

void gfx_backdrop(const gfx_backdrop_t *b, int x, int n, uint16_t *out)
{
    static const uint8_t order[4][4] = {{0, 12, 3, 15}, {8, 4, 11, 7}, {2, 14, 1, 13}, {10, 6, 9, 5}};
    for (int i = 0; i < n; i++, out += GFX_ROWS) {
        int32_t control[3][3], threshold[4];
        mix_across(b, x + i, control);
        for (int y = 0; y < 4; y++)
            threshold[y] = (2 * order[(x + i) & 3][y] + 1) << (FRACTION - 5);
        column(control, threshold, out);
        out[GFX_H] = 0;
    }
}
