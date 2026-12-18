#include <math.h>
#include <string.h>

#include "gfx/color.h"
#include "gfx/shape.h"
#include "gfx/span.h"
#include "test.h"

#define PI 3.14159265358979323846

enum { W = 64, H = 40 };

/* Coverage of a pixel row from a span, 0 outside. */
static void row_cover(const gfx_span_t *s, uint8_t *out, int w)
{
    memset(out, 0, (size_t)w);
    for (int x = s->x0; x < s->x1; x++) {
        if (x < 0 || x >= w)
            continue;
        out[x] = x < s->solid0    ? s->left[x - s->x0]
                 : x >= s->solid1 ? s->right[x - s->solid1]
                                  : s->fill;
    }
}

/* The polygon the design kit draws, with 24 pieces per corner. */
static int kit_polygon(double x, double y, double w, double h, double r, double *px, double *py)
{
    r = fmin(r, fmin(w, h) / 2 / 1.28);
    if (r <= 0.3) {
        double qx[4] = {x, x + w, x + w, x}, qy[4] = {y, y, y + h, y + h};
        memcpy(px, qx, sizeof qx);
        memcpy(py, qy, sizeof qy);
        return 4;
    }
    double e = r * 1.28, cx[25], cy[25];
    for (int i = 0; i <= 24; i++) {
        double t = i * PI / 2 / 24;
        cx[i] = e * (1 - pow(cos(t), 2 / 2.668));
        cy[i] = e * (1 - pow(sin(t), 2 / 2.668));
    }
    int n = 0;
    for (int i = 0; i <= 24; i++, n++)
        px[n] = x + cx[i], py[n] = y + cy[i];
    for (int i = 24; i >= 0; i--, n++)
        px[n] = x + w - cx[i], py[n] = y + cy[i];
    for (int i = 0; i <= 24; i++, n++)
        px[n] = x + w - cx[i], py[n] = y + h - cy[i];
    for (int i = 24; i >= 0; i--, n++)
        px[n] = x + cx[i], py[n] = y + h - cy[i];
    return n;
}

/* Exact across, 64 samples down each pixel. The polygon is convex. */
static void reference(const double *px, const double *py, int n, int row, double *out)
{
    for (int c = 0; c < W; c++)
        out[c] = 0;
    for (int s = 0; s < 64; s++) {
        double y = row + (s + 0.5) / 64, lo = 1e9, hi = -1e9;
        for (int i = 0; i < n; i++) {
            double x0 = px[i], y0 = py[i], x1 = px[(i + 1) % n], y1 = py[(i + 1) % n];
            if ((y0 <= y) == (y1 <= y))
                continue;
            double x = x0 + (y - y0) * (x1 - x0) / (y1 - y0);
            lo = fmin(lo, x);
            hi = fmax(hi, x);
        }
        for (int c = 0; c < W; c++)
            out[c] += fmax(0, fmin(c + 1, hi) - fmax(c, lo)) / 64 * 255;
    }
}

static gfx_round_t fx_round(double x, double y, double w, double h, double r)
{
    return (gfx_round_t){(gfx_fx_t)lround(x * 256), (gfx_fx_t)lround(y * 256),
                         (gfx_fx_t)lround(w * 256), (gfx_fx_t)lround(h * 256),
                         (gfx_fx_t)lround(r * 256)};
}

static int worst_against_reference(double x, double y, double w, double h, double r)
{
    double px[100], py[100];
    gfx_round_t g = fx_round(x, y, w, h, r);
    int n = kit_polygon(g.x / 256.0, g.y / 256.0, g.w / 256.0, g.h / 256.0, g.radius / 256.0, px,
                        py);
    int worst = 0;
    uint8_t row[W];
    double want[W];
    for (int y0 = 0; y0 < H; y0++) {
        gfx_span_t s;
        gfx_round_span(&g, y0, &s);
        CHECK(s.solid0 - s.x0 <= GFX_EDGE_MAX && s.x1 - s.solid1 <= GFX_EDGE_MAX);
        row_cover(&s, row, W);
        reference(px, py, n, y0, want);
        for (int x0 = 0; x0 < W; x0++) {
            int d = abs(row[x0] - (int)lround(want[x0]));
            worst = d > worst ? d : worst;
        }
    }
    return worst;
}

static void matches_a_fine_reference(void)
{
    srand(7);
    int worst = 0;
    for (int i = 0; i < 100; i++) {
        double w = 1 + rand() % 6000 / 100.0, h = 1 + rand() % 3600 / 100.0;
        double x = (W - w) * (rand() % 1000) / 1000.0, y = (H - h) * (rand() % 1000) / 1000.0;
        double r = rand() % 2600 / 100.0;
        int d = worst_against_reference(x, y, w, h, r);
        worst = d > worst ? d : worst;
        if (d > 10)
            printf("%.2f %.2f %.2f %.2f r %.2f: %d\n", x, y, w, h, r, d);
    }
    printf("rounded rectangles: worst %d/255 against the polygon at 64 samples\n", worst);
    CHECK(worst <= 10);
}

/* Reference drawn by the design kit: its polygon at 64 times the resolution, 64 x 40 each. */
static void matches_the_kit(void)
{
    static const double shapes[][5] = {
        {3.25, 2.5, 50.5, 30.75, 9}, {10, 5, 40, 30, 4},          {2.6, 3.1, 58.3, 34.2, 20},
        {20.4, 8.8, 17.3, 23.9, 2.1}, {1.5, 1.5, 61, 37, 23}, {5.7, 4.2, 30, 30, 0.25},
    };
    static uint8_t kit[6][H][W];
    FILE *f = fopen("tests/data/shape_kit.ref", "rb");
    CHECK(f && fread(kit, 1, sizeof kit, f) == sizeof kit);
    if (f)
        fclose(f);
    int worst = 0;
    for (int i = 0; i < 6; i++) {
        const double *q = shapes[i];
        gfx_round_t g = fx_round(q[0], q[1], q[2], q[3], q[4]);
        uint8_t row[W];
        for (int y = 0; y < H; y++) {
            gfx_span_t s;
            gfx_round_span(&g, y, &s);
            row_cover(&s, row, W);
            for (int x = 0; x < W; x++) {
                int d = abs(row[x] - kit[i][y][x]);
                worst = d > worst ? d : worst;
            }
        }
    }
    printf("rounded rectangles: worst %d/255 against the kit\n", worst);
    CHECK(worst <= 10);
}

/* Partly covered pixels never need more room than a span has, up to the largest radius. */
static void edges_fit(void)
{
    for (int r = 0; r <= GFX_FX(140); r += 61) {
        for (int f = 0; f < 256; f += 37) {
            gfx_round_t g = {f - GFX_FX(400), f * 3, GFX_FX(400) + f, GFX_FX(400) - f, r};
            for (int y = -1; y < 402; y++) {
                gfx_span_t s;
                gfx_round_span(&g, y, &s);
                CHECK(s.x0 <= s.solid0 && s.solid0 <= s.solid1 && s.solid1 <= s.x1);
                CHECK(s.solid0 - s.x0 <= GFX_EDGE_MAX && s.x1 - s.solid1 <= GFX_EDGE_MAX);
            }
        }
    }
    /* A circle the size of the screen and thin slivers put both sides in the same pixels. */
    gfx_round_t shapes[] = {{GFX_FX(0.5), 0, GFX_FX(400), GFX_FX(400), GFX_FX(200)},
                            {100, 50, 40, GFX_FX(30), GFX_FX(10)},
                            {GFX_FX(3.7), GFX_FX(2.2), GFX_FX(1.3), GFX_FX(0.6), GFX_FX(3)}};
    for (int i = 0; i < 3; i++) {
        for (int y = -1; y < 402; y++) {
            gfx_span_t s;
            gfx_round_span(&shapes[i], y, &s);
            CHECK(s.solid0 - s.x0 <= GFX_EDGE_MAX && s.x1 - s.solid1 <= GFX_EDGE_MAX);
        }
    }
}

static void extremes_are_safe(void)
{
    gfx_span_t s;
    gfx_round_t g[] = {
        {INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX},
        {INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX, INT32_MIN},
        {-GFX_FX(1e6), 0, GFX_FX(2e6), GFX_FX(100), GFX_FX(20)},
        {0, 0, 0, GFX_FX(5), 0},
        {0, 0, GFX_FX(5), -3, 0},
    };
    for (int i = 0; i < 5; i++) {
        for (int y = -3; y < 60; y++) {
            gfx_round_span(&g[i], y, &s);
            CHECK(s.x0 <= s.solid0 && s.solid0 <= s.solid1 && s.solid1 <= s.x1);
        }
        gfx_round_span(&g[i], INT32_MAX, &s);
        CHECK_EQ(s.x0, s.x1);
        gfx_round_span(&g[i], INT32_MIN, &s);
        CHECK_EQ(s.x0, s.x1);
    }
    gfx_round_span(&g[3], 1, &s);
    CHECK_EQ(s.x0, s.x1);
    gfx_round_span(&g[2], 50, &s);
    CHECK_EQ(s.solid0, -16384);
    CHECK_EQ(s.solid1, 16384);
}

/* A row covered from one side to the other sums to the shape's area. */
static void area_is_exact(void)
{
    gfx_round_t g = fx_round(3.3, 2.7, 41.6, 27.9, 11);
    double sum = 0;
    for (int y = 0; y < H; y++) {
        gfx_span_t s;
        uint8_t row[W];
        gfx_round_span(&g, y, &s);
        row_cover(&s, row, W);
        for (int x = 0; x < W; x++)
            sum += row[x] / 255.0;
    }
    double px[100], py[100], area = 0;
    int n = kit_polygon(g.x / 256.0, g.y / 256.0, g.w / 256.0, g.h / 256.0, g.radius / 256.0, px,
                        py);
    for (int i = 0; i < n; i++)
        area += px[i] * py[(i + 1) % n] - px[(i + 1) % n] * py[i];
    CHECK(fabs(sum - area / 2) < 0.5);
}

/* Coverage of the overlap of [a0, a1) with pixel c, in 1/256 px. */
static int overlap(int a0, int a1, int c)
{
    int lo = a0 > c * 256 ? a0 : c * 256, hi = a1 < c * 256 + 256 ? a1 : c * 256 + 256;
    return hi > lo ? hi - lo : 0;
}

/* Rows that no corner reaches cover each pixel as much as the rectangle does. */
static void straight_rows_are_rectangles(void)
{
    srand(11);
    for (int i = 0; i < 20000; i++) {
        int w = 1 + rand() % 6000, h = 1 + rand() % 6000, r = i % 2 ? 0 : rand() % 1200;
        gfx_round_t g = {rand() % 5000 - 1000, rand() % 2000 - 1000, w, h, r};
        int reach = r * 32 / 25 + 256; /* Where corners can still be. */
        for (int y = (g.y >> 8) - 1; y <= (g.y + h) >> 8; y++) {
            if (r && (y * 256 < g.y + reach || y * 256 + 256 > g.y + h - reach))
                continue;
            gfx_span_t s;
            gfx_round_span(&g, y, &s);
            int rows = overlap(g.y, g.y + h, y);
            if (!rows) {
                CHECK_EQ(s.x0, s.x1);
                continue;
            }
            CHECK_EQ(s.x0, g.x >> 8);
            CHECK_EQ(s.x1, (g.x + w + 255) >> 8);
            CHECK(s.solid0 - s.x0 <= 1 && s.x1 - s.solid1 <= 1);
            for (int c = s.x0; c < s.x1; c++) {
                int want = (overlap(g.x, g.x + w, c) * rows * 255 + 32768) >> 16;
                int got = c < s.solid0   ? s.left[c - s.x0]
                          : c < s.solid1 ? s.fill
                                         : s.right[c - s.solid1];
                CHECK_EQ(got, want);
            }
        }
    }
}

/* Drawing a shape blends its spans row by row, wherever it lies, however it is clipped. */
static void drawn_as_its_spans(void)
{
    enum { SW = 40, SH = 30 };
    static uint16_t a[SW * SH], b[SW * SH];
    srand(3);
    for (int i = 0; i < 6000; i++) {
        bool rgb = i & 1;
        gfx_round_t g = {rand() % 11000 - 1500, rand() % 8000 - 1000, rand() % 9000 + 1,
                         rand() % 7000 + 1, rand() % 5000 - 100};
        if (i % 3 == 0) { /* Whole pixels, so that sides and corners repeat. */
            g.x &= ~255;
            g.y &= ~255;
            g.w = (g.w + 255) & ~255;
            g.h = (g.h + 255) & ~255;
        }
        gfx_rect_t clip = {(int16_t)(rand() % 12 - 2), (int16_t)(rand() % 10 - 2),
                           (int16_t)(rand() % 44), (int16_t)(rand() % 34)};
        gfx_ink_t ink = {(uint16_t)(rgb ? rand() : rand() % 16),
                         (uint8_t)(i % 4 ? 255 : rand() % 256)};
        for (int j = 0; j < SW * SH; j++)
            a[j] = b[j] = (uint16_t)rand();
        gfx_surface_t sa, sb;
        gfx_surface_init(&sa, a, SW, SH, rgb ? GFX_RGB565 : GFX_WHITE4);
        gfx_surface_init(&sb, b, SW, SH, rgb ? GFX_RGB565 : GFX_WHITE4);
        gfx_surface_clip(&sa, &clip);
        gfx_surface_clip(&sb, &clip);
        gfx_surface_clean(&sa);
        gfx_surface_clean(&sb);
        gfx_round(&sa, &g, ink);
        for (int y = 0; y < SH; y++) {
            gfx_span_t s;
            gfx_round_span(&g, y, &s);
            gfx_ink_t run = {ink.value, (uint8_t)((ink.alpha * s.fill + 127) / 255)};
            gfx_blend_row(&sb, s.x0, y, s.solid0 - s.x0, s.left, ink);
            gfx_blend_row(&sb, s.solid0, y, s.solid1 - s.solid0, NULL, run);
            gfx_blend_row(&sb, s.solid1, y, s.x1 - s.solid1, s.right, ink);
        }
        CHECK(!memcmp(a, b, sizeof a));
        CHECK_EQ(sa.dirty_x0, sb.dirty_x0);
        CHECK_EQ(sa.dirty_x1, sb.dirty_x1);
    }
}

static void drawing(void)
{
    enum { SW = 50, SH = 30 };
    uint16_t px[SW * SH];
    uint8_t white[GFX_STRIDE_WHITE4(SW) * SH];
    gfx_surface_t s, w;
    gfx_surface_init(&s, px, SW, SH, GFX_RGB565);
    gfx_surface_init(&w, white, SW, SH, GFX_WHITE4);

    /* A rectangle with fractional edges: the first and last rows are partly covered across. */
    memset(px, 0, sizeof px);
    gfx_round(&s, &(gfx_round_t){GFX_FX(2), GFX_FX(3.5), GFX_FX(20), GFX_FX(10), 0},
              (gfx_ink_t){0xffff, 255});
    CHECK_EQ(px[3 * SW + 10], gfx_mix565(0, 0xffff, 128));
    CHECK_EQ(px[4 * SW + 2], 0xffff);
    CHECK_EQ(px[13 * SW + 21], gfx_mix565(0, 0xffff, 128));
    CHECK_EQ(px[14 * SW + 10], 0);

    /* The clip holds for every part of a row. */
    memset(white, 0, sizeof white);
    gfx_surface_clip(&w, &(gfx_rect_t){5, 4, 10, 6});
    gfx_surface_clean(&w);
    gfx_round(&w, &(gfx_round_t){GFX_FX(-3.3), GFX_FX(-2.1), GFX_FX(60), GFX_FX(40), GFX_FX(12)},
              (gfx_ink_t){15, 255});
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++)
            CHECK_EQ(white[y * GFX_STRIDE_WHITE4(SW) + x / 2] >> (x & 1) * 4 & 15,
                     x >= 5 && x < 15 && y >= 4 && y < 10 ? 15 : 0);
    CHECK_EQ(w.dirty_x0, 5);
    CHECK_EQ(w.dirty_x1, 15);

    memset(px, 0, sizeof px);
    gfx_rect(&s, -5, 28, 8, 100, (gfx_ink_t){0x1234, 255});
    gfx_rect(&s, INT32_MAX - 2, 0, 100, 5, (gfx_ink_t){0x1234, 255});
    gfx_rect(&s, 0, INT32_MIN, 10, 5, (gfx_ink_t){0x1234, 255});
    int lit = 0;
    for (int i = 0; i < SW * SH; i++)
        lit += px[i] == 0x1234;
    CHECK_EQ(lit, 6);

    /* Pictures: the straight part is copied, corners blend with what is under them. */
    uint16_t pic[20 * 16];
    for (int i = 0; i < 20 * 16; i++)
        pic[i] = (uint16_t)(i * 97);
    gfx_image_t im = {pic, 18, 16, 20};
    for (int i = 0; i < SW * SH; i++)
        px[i] = 0x0841;
    gfx_surface_clip(&s, &(gfx_rect_t){0, 0, 40, SH});
    gfx_image(&s, &im, 25, 3, GFX_FX(5));
    CHECK_EQ(px[3 * SW + 25], 0x0841);
    CHECK_EQ(px[10 * SW + 25], pic[7 * 20]);
    CHECK_EQ(px[3 * SW + 33], pic[8]);
    CHECK_EQ(px[18 * SW + 32], pic[15 * 20 + 7]);
    CHECK_EQ(px[18 * SW + 40], 0x0841);
    CHECK_EQ(px[19 * SW + 30], 0x0841);
    gfx_span_t sp;
    gfx_round_span(&(gfx_round_t){GFX_FX(25), GFX_FX(3), GFX_FX(18), GFX_FX(16), GFX_FX(5)}, 3,
                   &sp);
    CHECK_EQ(px[3 * SW + sp.x0 + 3], gfx_mix565(0x0841, pic[sp.x0 + 3 - 25], sp.left[3]));
    gfx_image(&w, &im, 0, 0, 0);
}

int main(void)
{
    matches_a_fine_reference();
    matches_the_kit();
    edges_fit();
    extremes_are_safe();
    area_is_exact();
    straight_rows_are_rectangles();
    drawn_as_its_spans();
    drawing();
    TEST_END();
}
