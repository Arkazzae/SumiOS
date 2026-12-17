#include "gfx/assets.h"

#include <string.h>

#include "gfx/font.h"
#include "gfx/text.h"
#include "test.h"

static const gfx_font_t *const fonts[] = {
    &gfx_font_inter_12_500, &gfx_font_inter_12_600, &gfx_font_inter_14_500, &gfx_font_inter_14_600,
    &gfx_font_inter_15_500, &gfx_font_inter_15_600, &gfx_font_inter_17_600, &gfx_font_inter_19_700,
    &gfx_font_clock_44,     &gfx_font_clock_62,     &gfx_font_mono_13,
};

static const gfx_icon_t *const icons[] = {
    &gfx_icon_bluetooth, &gfx_icon_calculator, &gfx_icon_clock, &gfx_icon_done, &gfx_icon_file,
    &gfx_icon_files, &gfx_icon_install, &gfx_icon_lock, &gfx_icon_moon, &gfx_icon_music,
    &gfx_icon_mute, &gfx_icon_next, &gfx_icon_notes, &gfx_icon_pause, &gfx_icon_play,
    &gfx_icon_previous, &gfx_icon_recorder, &gfx_icon_remote, &gfx_icon_search, &gfx_icon_send,
    &gfx_icon_settings, &gfx_icon_snake, &gfx_icon_sound, &gfx_icon_store, &gfx_icon_terminal,
    &gfx_icon_text, &gfx_icon_timer, &gfx_icon_weather, &gfx_icon_wifi_1, &gfx_icon_wifi_2,
    &gfx_icon_wifi,
};

enum { H_MAX = 80 };

typedef struct {
    int w, h, x, y;
    uint8_t level[H_MAX][GFX_GLYPH_W_MAX];
} picture_t;

/* Decodes a whole bitmap the slow way, straight from the description in font.h. Returns false when
 * the code does not end with the last pixel. */
static bool decode(const uint8_t *b, picture_t *p)
{
    memset(p, 0, sizeof *p);
    p->w = b[0];
    p->h = b[1];
    p->x = (int8_t)b[2];
    p->y = (int8_t)b[3];
    if (p->w > GFX_GLYPH_W_MAX || p->h > H_MAX)
        return false;
    int n = p->w * p->h, i = 0, half = 7;
#define NEXT() (half++, b[half / 2] >> (half & 1) * 4 & 15)
    while (i < n) {
        int v = NEXT(), run = 1, value = v, copy = 0;
        if (v == 0) {
            int k = NEXT();
            run = k < 8 ? k + 1 : k - 7;
            value = k < 8 ? 0 : 15;
        } else if (v == 15) {
            run = NEXT() + 2;
            copy = 1;
        }
        if (i + run > n)
            return false;
        for (; run--; i++) {
            int x = i % p->w, y = i / p->w;
            p->level[y][x] = (uint8_t)(copy ? (y ? p->level[y - 1][x] : 0) : value);
        }
    }
#undef NEXT
    return true;
}

/* Bitmaps are cut to the ink, so every edge row and column has some. */
static bool tight(const picture_t *p)
{
    if (!p->w || !p->h)
        return p->w == p->h;
    int top = 0, bottom = 0, left = 0, right = 0;
    for (int x = 0; x < p->w; x++) {
        top |= p->level[0][x];
        bottom |= p->level[p->h - 1][x];
    }
    for (int y = 0; y < p->h; y++) {
        left |= p->level[y][0];
        right |= p->level[y][p->w - 1];
    }
    return top && bottom && left && right;
}

static bool disjoint(const picture_t *a, const picture_t *b)
{
    for (int y = 0; y < b->h; y++) {
        for (int x = 0; x < b->w; x++) {
            int ax = b->x + x - a->x, ay = b->y + y - a->y;
            if (b->level[y][x] && ax >= 0 && ax < a->w && ay >= 0 && ay < a->h && a->level[ay][ax])
                return false;
        }
    }
    return true;
}

static int glyph_count(const gfx_font_t *f)
{
    const gfx_range_t *last = &f->ranges[f->range_count - 1];
    return last->glyph + last->count;
}

static void test_fonts(void)
{
    static picture_t base, mark;
    for (size_t i = 0; i < sizeof fonts / sizeof fonts[0]; i++) {
        const gfx_font_t *f = fonts[i];
        int count = 0;
        for (int r = 0; r < f->range_count; r++) {
            CHECK_EQ(f->ranges[r].glyph, count);
            CHECK(r == 0 || f->ranges[r].first > f->ranges[r - 1].first + f->ranges[r - 1].count);
            count += f->ranges[r].count;
        }
        const gfx_range_t *last = &f->ranges[f->range_count - 1];
        CHECK_EQ(last->first, 0xfffd);
        CHECK_EQ(f->missing, last->glyph);
        for (int g = 0; g < glyph_count(f); g++) {
            const gfx_glyph_t *gl = &f->glyphs[g];
            CHECK(decode(f->data + gl->bitmap, &base));
            CHECK(tight(&base));
            if (gl->mark) {
                CHECK(decode(f->data + f->marks[gl->mark - 1], &mark));
                CHECK(tight(&mark));
                CHECK(mark.w > 0);
                CHECK(disjoint(&base, &mark));
            }
        }
    }
}

static int utf8(uint32_t c, char *out)
{
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    if (c < 0x800) {
        out[0] = (char)(0xc0 | c >> 6);
        out[1] = (char)(0x80 | (c & 63));
        return 2;
    }
    out[0] = (char)(0xe0 | c >> 12);
    out[1] = (char)(0x80 | (c >> 6 & 63));
    out[2] = (char)(0x80 | (c & 63));
    return 3;
}

/* text.c draws every character of every font as the slow decoder above reads it. */
static void test_drawing(void)
{
    enum { S = 128, X = 32, Y = 96 };
    static uint8_t pixels[GFX_STRIDE_WHITE4(S) * S];
    static picture_t base, mark;
    for (size_t i = 0; i < sizeof fonts / sizeof fonts[0]; i++) {
        const gfx_font_t *f = fonts[i];
        gfx_style_t style = {f, GFX_LEFT, 0, {15, 255}};
        for (int r = 0; r < f->range_count; r++) {
            for (int k = 0; k < f->ranges[r].count; k++) {
                const gfx_glyph_t *g = &f->glyphs[f->ranges[r].glyph + k];
                decode(f->data + g->bitmap, &base);
                memset(&mark, 0, sizeof mark);
                if (g->mark)
                    decode(f->data + f->marks[g->mark - 1], &mark);
                gfx_surface_t s;
                memset(pixels, 0, sizeof pixels);
                gfx_surface_init(&s, pixels, S, S, GFX_WHITE4);
                char text[4];
                int len = utf8(f->ranges[r].first + (uint32_t)k, text);
                CHECK_EQ(gfx_text(&s, X, Y, text, (size_t)len, &style), g->advance);
                int wrong = 0;
                for (int y = 0; y < S; y++) {
                    for (int x = 0; x < S; x++) {
                        int want = 0;
                        for (const picture_t *p = &base; p; p = p == &base ? &mark : NULL) {
                            int u = x - X - p->x, v = y - Y - p->y;
                            if (u >= 0 && u < p->w && v >= 0 && v < p->h)
                                want |= p->level[v][u];
                        }
                        int got = pixels[y * GFX_STRIDE_WHITE4(S) + x / 2] >> (x & 1) * 4 & 15;
                        wrong += got != want;
                    }
                }
                CHECK_EQ(wrong, 0);
            }
        }
    }
}

/* Every letter of these languages has its own glyph in every text font. */
static void test_languages(void)
{
    static const char *const letters[] = {
        "ĄąĆćĘęŁłŃńÓóŚśŹźŻż",          /* Polish */
        "ÁáČčĎďÉéĚěÍíŇňÓóŘřŠšŤťÚúŮůÝýŽž", /* Czech */
        "ÁáÉéÍíÓóÖöŐőÚúÜüŰű",          /* Hungarian */
        "ÇçĞğİıÖöŞşÜü",                /* Turkish */
        "ĂăÂâÎîȘșȚț",                  /* Romanian */
    };
    for (size_t i = 0; i < sizeof fonts / sizeof fonts[0]; i++) {
        const gfx_font_t *f = fonts[i];
        if (f == &gfx_font_clock_44 || f == &gfx_font_clock_62)
            continue;
        const gfx_glyph_t *box = &f->glyphs[f->missing];
        for (size_t l = 0; l < sizeof letters / sizeof letters[0]; l++) {
            const char *s = letters[l], *end = s + strlen(s);
            while (s < end) {
                uint32_t c = gfx_utf8(&s, end);
                int found = 0;
                for (int r = 0; r < f->range_count; r++) {
                    const gfx_range_t *range = &f->ranges[r];
                    if (c - range->first < range->count) {
                        const gfx_glyph_t *g = &f->glyphs[range->glyph + c - range->first];
                        found = g->bitmap != box->bitmap || g->mark;
                    }
                }
                if (!found)
                    printf("font %zu has no U+%04X\n", i, (unsigned)c);
                CHECK(found);
            }
        }
    }
}

/* Each icon starts a contour, has coordinates for every count and ends. */
static void test_icons(void)
{
    for (size_t i = 0; i < sizeof icons / sizeof icons[0]; i++) {
        const uint8_t *p = icons[i]->data;
        CHECK_EQ(*p >> 6, GFX_PATH_MOVE);
        int contours = 0;
        while (*p >> 6 != GFX_PATH_END || *p & 63) {
            int op = *p >> 6, count = *p & 63;
            CHECK(count > 0);
            if (op == GFX_PATH_MOVE) {
                CHECK_EQ(count, 1);
                contours++;
            }
            p += 1 + count * (op == GFX_PATH_QUAD ? 4 : 2);
        }
        CHECK(contours > 0);
    }
}

int main(void)
{
    test_fonts();
    test_drawing();
    test_languages();
    test_icons();
    TEST_END();
}
