#include <string.h>

#include "../components/gfx/src/rows.h"
#include "gfx/color.h"
#include "gfx/surface.h"
#include "test.h"

enum { W = 21, H = 5 };

static unsigned level_at(const gfx_surface_t *s, int x, int y)
{
    const uint8_t *row = (const uint8_t *)s->pixels + y * s->stride;
    return row[x / 2] >> (x & 1) * 4 & 15;
}

static void solid_rows_touch_nothing_else(void)
{
    uint8_t white[GFX_STRIDE_WHITE4(W) * H];
    uint16_t color[W * H];
    for (int x0 = -3; x0 < W + 3; x0++) {
        for (int n = 0; n < W + 6; n++) {
            gfx_surface_t a, b;
            memset(white, 0x33, sizeof white);
            for (int i = 0; i < W * H; i++)
                color[i] = 0x1234;
            gfx_surface_init(&a, white, W, H, GFX_WHITE4);
            gfx_surface_init(&b, color, W, H, GFX_RGB565);
            gfx_blend_row(&a, x0, 2, n, NULL, (gfx_ink_t){9, 255});
            gfx_blend_row(&b, x0, 2, n, NULL, (gfx_ink_t){0xabcd, 255});
            for (int y = 0; y < H; y++) {
                for (int x = 0; x < W; x++) {
                    bool in = y == 2 && x >= x0 && x < x0 + n;
                    CHECK_EQ(level_at(&a, x, y), in ? 9 : 3);
                    CHECK_EQ(color[y * W + x], in ? 0xabcd : 0x1234);
                }
            }
        }
    }
}

static void clip_and_dirty_columns(void)
{
    uint16_t color[W * H] = {0};
    gfx_surface_t s;
    gfx_surface_init(&s, color, W, H, GFX_RGB565);
    CHECK_EQ(s.dirty_x1, W);
    gfx_surface_clean(&s);
    gfx_surface_clip(&s, &(gfx_rect_t){5, -2, 6, 4});
    CHECK_EQ(s.clip.y, 0);
    CHECK_EQ(s.clip.h, 2);
    gfx_blend_row(&s, 0, 3, W, NULL, (gfx_ink_t){0xffff, 255});
    CHECK(s.dirty_x0 >= s.dirty_x1);
    gfx_clear(&s, 0xffff);
    CHECK_EQ(s.dirty_x0, 5);
    CHECK_EQ(s.dirty_x1, 11);
    int lit = 0;
    for (int i = 0; i < W * H; i++)
        lit += color[i] == 0xffff;
    CHECK_EQ(lit, 12);
    gfx_surface_clip(&s, &(gfx_rect_t){50, 50, 5, 5});
    gfx_clear(&s, 0x0001);
    CHECK_EQ(color[0], 0);

    /* Columns an app wrote itself: inside the surface whatever the clip, and nothing when empty. */
    gfx_surface_clean(&s);
    gfx_surface_dirty(&s, 7, 7);
    gfx_surface_dirty(&s, 9, 3);
    CHECK(s.dirty_x0 >= s.dirty_x1);
    gfx_surface_dirty(&s, -30, 2);
    CHECK_EQ(s.dirty_x0, 0);
    CHECK_EQ(s.dirty_x1, 2);
    gfx_surface_dirty(&s, 15, 900);
    CHECK_EQ(s.dirty_x0, 0);
    CHECK_EQ(s.dirty_x1, W);
    gfx_surface_clean(&s);
    gfx_surface_dirty(&s, W, W + 5);
    gfx_surface_dirty(&s, -5, 0);
    CHECK(s.dirty_x0 >= s.dirty_x1);
    gfx_surface_dirty(&s, 4, 6);
    gfx_surface_dirty(&s, 4, 3);
    CHECK_EQ(s.dirty_x0, 4);
    CHECK_EQ(s.dirty_x1, 6);
}

static void coverage_is_exact_at_the_ends_and_monotonic(void)
{
    uint8_t cover[256], white[128];
    uint16_t color[256];
    for (int i = 0; i < 256; i++)
        cover[i] = (uint8_t)i;
    gfx_surface_t a, b;
    memset(white, 0, sizeof white);
    memset(color, 0, sizeof color);
    gfx_surface_init(&a, white, 256, 1, GFX_WHITE4);
    gfx_surface_init(&b, color, 256, 1, GFX_RGB565);
    gfx_blend_row(&a, 0, 0, 256, cover, (gfx_ink_t){15, 255});
    gfx_blend_row(&b, 0, 0, 256, cover, (gfx_ink_t){0xffff, 255});
    CHECK_EQ(level_at(&a, 0, 0), 0);
    CHECK_EQ(level_at(&a, 255, 0), 15);
    CHECK_EQ(color[0], 0);
    CHECK_EQ(color[255], 0xffff);
    for (int i = 0; i < 256; i++)
        CHECK_EQ(level_at(&a, i, 0), (i * 15 + 127) / 255);
    for (int i = 1; i < 256; i++)
        CHECK((color[i] & 31) >= (color[i - 1] & 31));
}

/* Many rows at once give what one row after another gives, pixels and dirty columns alike. */
static void rows_match_single_rows(void)
{
    enum { SW = 23, SH = 9 };
    static const gfx_rect_t clips[] = {{0, 0, SW, SH}, {3, 2, 11, 5}, {0, 4, SW, 1}, {5, 0, 0, SH}};
    uint8_t cover[SW + 10];
    for (int i = 0; i < SW + 10; i++)
        cover[i] = (uint8_t)(i % 4 ? i * 37 : i % 8 ? 255 : 0);
    srand(5);
    for (int i = 0; i < 4000; i++) {
        bool rgb = i & 1;
        uint16_t a[SW * SH], b[SW * SH];
        for (int j = 0; j < SW * SH; j++)
            a[j] = b[j] = (uint16_t)rand();
        gfx_surface_t one, many;
        gfx_surface_init(&one, a, SW, SH, rgb ? GFX_RGB565 : GFX_WHITE4);
        gfx_surface_init(&many, b, SW, SH, rgb ? GFX_RGB565 : GFX_WHITE4);
        gfx_surface_clip(&one, &clips[i / 2 % 4]);
        gfx_surface_clip(&many, &clips[i / 2 % 4]);
        gfx_surface_clean(&one);
        gfx_surface_clean(&many);
        int x = rand() % (SW + 6) - 3, y = rand() % (SH + 6) - 3;
        int n = i % 3 ? 1 + rand() % 3 : rand() % (SW + 2) - 1, rows = rand() % (SH + 2) - 1;
        const uint8_t *c = i % 5 ? cover + rand() % 10 : NULL;
        uint8_t alpha = (uint8_t)(i % 4 ? 255 : rand() % 3 ? rand() : 0);
        gfx_ink_t ink = {(uint16_t)(rgb ? rand() : rand() % 16), alpha};
        for (int r = 0; r < rows; r++)
            gfx_blend_row(&one, x, y + r, n, c, ink);
        gfx_blend_rows(&many, x, y, n, rows, c, ink);
        CHECK(!memcmp(a, b, sizeof a));
        CHECK_EQ(many.dirty_x0, one.dirty_x0);
        CHECK_EQ(many.dirty_x1, one.dirty_x1);
    }
    /* Rows far outside never overflow. */
    uint16_t a[SW * SH] = {0};
    gfx_surface_t s;
    gfx_surface_init(&s, a, SW, SH, GFX_RGB565);
    gfx_blend_rows(&s, 0, INT32_MAX - 1, SW, INT32_MAX, NULL, (gfx_ink_t){1, 255});
    gfx_blend_rows(&s, 0, INT32_MIN, SW, INT32_MAX, NULL, (gfx_ink_t){1, 255});
    CHECK_EQ(a[0], 0);
    gfx_blend_rows(&s, 0, -5, SW, INT32_MAX, NULL, (gfx_ink_t){1, 255});
    CHECK_EQ(a[0], 1);
    CHECK_EQ(a[SW * SH - 1], 1);
}

int main(void)
{
    solid_rows_touch_nothing_else();
    clip_and_dirty_columns();
    coverage_is_exact_at_the_ends_and_monotonic();
    rows_match_single_rows();
    TEST_END();
}
