#include "gfx/text.h"

#include <string.h>

#include "gfx/assets.h"
#include "gfx/font.h"
#include "test.h"

static const gfx_font_t *const fonts[] = {
    &gfx_font_inter_12_500, &gfx_font_inter_12_600, &gfx_font_inter_14_500, &gfx_font_inter_14_600,
    &gfx_font_inter_15_500, &gfx_font_inter_15_600, &gfx_font_inter_17_600, &gfx_font_inter_19_700,
    &gfx_font_clock_44,     &gfx_font_clock_62,     &gfx_font_mono_13,
};
enum { FONTS = sizeof fonts / sizeof fonts[0] };

static uint8_t pixels[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static uint8_t before[sizeof pixels];

static gfx_surface_t screen(void)
{
    gfx_surface_t s;
    memset(pixels, 0, sizeof pixels);
    gfx_surface_init(&s, pixels, GFX_W, GFX_H, GFX_WHITE4);
    return s;
}

static int level(int x, int y)
{
    return pixels[y * GFX_STRIDE_WHITE4(GFX_W) + x / 2] >> (x & 1) * 4 & 15;
}

static gfx_style_t style(const gfx_font_t *f, gfx_align_t align, int track)
{
    return (gfx_style_t){f, align, (int8_t)track, {15, 255}};
}

static int draw(gfx_surface_t *s, int x, int y, const char *t, gfx_align_t align, int track,
                const gfx_font_t *f)
{
    gfx_style_t st = style(f, align, track);
    return gfx_text(s, x, y, t, strlen(t), &st);
}

/* Reference drawn by the design kit: strings in every font, alignment and track, as 16 levels.
 * The Polish line has one pixel at level 4 where the kit has 3. */
static void test_kit(void)
{
    FILE *file = fopen("tests/data/text_kit.ref", "rb");
    CHECK(file);
    if (!file)
        return;
    static uint8_t data[1 << 16];
    size_t size = fread(data, 1, sizeof data, file);
    fclose(file);
    const uint8_t *p = data + 2;
    for (int n = data[0] | data[1] << 8; n--;) {
        int font = p[0], x = (int16_t)(p[1] | p[2] << 8), y = (int16_t)(p[3] | p[4] << 8);
        int align = p[5], track = (int8_t)p[6], width = p[7] | p[8] << 8;
        int allowed = p[9], len = p[10];
        char text[256];
        memcpy(text, p + 11, (size_t)len);
        text[len] = 0;
        p += 11 + len;
        int x0 = p[0], y0 = p[1], w = p[2], h = p[3];
        p += 4;

        gfx_surface_t s = screen();
        gfx_style_t st = style(fonts[font], (gfx_align_t)align, track);
        if (width)
            gfx_text_ellipsis(&s, x, y, text, (size_t)len, width, &st);
        else
            gfx_text(&s, x, y, text, (size_t)len, &st);
        int wrong = 0;
        for (int j = 0; j < GFX_H; j++) {
            for (int i = 0; i < GFX_W; i++) {
                int k = (j - y0) * w + i - x0, want = 0;
                if (i >= x0 && i < x0 + w && j >= y0 && j < y0 + h)
                    want = p[k / 2] >> (k & 1) * 4 & 15;
                wrong += level(i, j) != want;
            }
        }
        /* Where two glyphs overlap, Pillow combines them in its own way and gfx blends one over the
         * other. The cases say how many pixels that changes. */
        if (wrong > allowed)
            printf("kit: \"%s\" differs in %d pixels\n", text, wrong);
        CHECK(wrong <= allowed);
        p += (w * h + 1) / 2;
    }
    CHECK_EQ(p - data, size);
}

static void test_utf8(void)
{
    static const struct {
        const char *s;
        uint32_t c;
        int used;
    } cases[] = {
        {"A", 'A', 1},
        {"\xc3\xa9", 0xe9, 2},
        {"\xe2\x80\xa6", 0x2026, 3},
        {"\xf0\x9f\x98\x80", 0x1f600, 4},
        {"\xf4\x8f\xbf\xbf", 0x10ffff, 4},
        {"\x80", 0xfffd, 1},         /* continuation alone */
        {"\xc0\xaf", 0xfffd, 1},     /* overlong */
        {"\xe0\x80\xaf", 0xfffd, 1}, /* overlong */
        {"\xed\xa0\x80", 0xfffd, 1}, /* surrogate */
        {"\xf4\x90\x80\x80", 0xfffd, 1},
        {"\xf8\x88\x80\x80", 0xfffd, 1},
        {"\xe2\x80", 0xfffd, 1}, /* cut short */
        {"\xe2\x41\x41", 0xfffd, 1},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        const char *s = cases[i].s, *end = s + strlen(s);
        CHECK_EQ(gfx_utf8(&s, end), cases[i].c);
        CHECK_EQ(s - cases[i].s, cases[i].used);
    }
    const char *s = "x", *end = s;
    CHECK_EQ(gfx_utf8(&s, end), 0);
    CHECK(s == end);
}

static void test_missing(void)
{
    const gfx_font_t *f = &gfx_font_inter_15_500;
    int box = gfx_text_width(f, "\xef\xbf\xbd", 3, 0);
    CHECK(box > 0);
    CHECK_EQ(gfx_text_width(f, "\xf0\x9f\x98\x80", 4, 0), box); /* emoji */
    CHECK_EQ(gfx_text_width(f, "\xe2\x80\x9b", 3, 0), box);     /* filled gap in the table */
    CHECK_EQ(gfx_text_width(f, "\xff", 1, 0), box);
    CHECK_EQ(gfx_text_width(f, "\0", 1, 0), box);
    const gfx_font_t *clock = &gfx_font_clock_62;
    CHECK_EQ(gfx_text_width(clock, "A", 1, 0), gfx_text_width(clock, "\xff", 1, 0));
    /* Broken bytes each give one box. */
    CHECK_EQ(gfx_text_width(f, "\xe2\x80", 2, 0), 2 * box);

    gfx_surface_t s = screen();
    draw(&s, 20, 40, "\xc5\x89", GFX_LEFT, 0, f); /* not in Inter */
    int lit = 0;
    for (int j = 0; j < GFX_H; j++)
        for (int i = 0; i < GFX_W; i++)
            lit += level(i, j) != 0;
    CHECK(lit > 10);
}

static void test_empty(void)
{
    gfx_surface_t s = screen();
    for (int a = GFX_LEFT; a <= GFX_RIGHT; a++)
        CHECK_EQ(draw(&s, 120, 60, "", (gfx_align_t)a, -32, &gfx_font_clock_62), 0);
    gfx_style_t st = style(&gfx_font_inter_15_500, GFX_LEFT, 0);
    CHECK_EQ(gfx_text_ellipsis(&s, 10, 60, "", 0, 0, &st), 0);
    CHECK_EQ(gfx_text_width(&gfx_font_inter_15_500, "", 0, 16), 0);
    CHECK_EQ(gfx_text_fit(&gfx_font_inter_15_500, "", 0, 0, 100), 0);
    static const uint8_t zero[sizeof pixels];
    CHECK(memcmp(pixels, zero, sizeof pixels) == 0);
}

/* A row of glyphs from far left, through the screen, to far right, and the same at x = 0. */
static void test_long(void)
{
    enum { N = 200000 };
    static char text[N + 1];
    memset(text, 'm', N);
    const gfx_font_t *f = &gfx_font_inter_15_500;
    int m = gfx_text_width(f, "m", 1, 0);
    CHECK_EQ(gfx_text_width(f, text, N, 0), N * m);
    CHECK_EQ(gfx_text_width(f, text, N, 5), (N * (m * 16 + 5) + 8) / 16);
    CHECK_EQ(gfx_text_fit(f, text, N, 0, 1000), 1000 / m);
    CHECK_EQ(gfx_text_fit(f, text, N, 0, -5), 0);

    gfx_surface_t s = screen();
    CHECK_EQ(draw(&s, -(N / 2) * m, 60, text, GFX_LEFT, 0, f), N * m);
    memcpy(before, pixels, sizeof pixels);
    s = screen();
    draw(&s, 0, 60, text, GFX_LEFT, 0, f);
    CHECK(memcmp(before, pixels, sizeof pixels) == 0);

    s = screen();
    draw(&s, -1000000, 60, "far away", GFX_LEFT, 0, f);
    draw(&s, 1000000, 60, "far away", GFX_RIGHT, 0, f);
    draw(&s, 10, -1000, "far away", GFX_LEFT, 0, f);
    draw(&s, 10, 1000, "far away", GFX_LEFT, 0, f);
    static const uint8_t zero[sizeof pixels];
    CHECK(memcmp(pixels, zero, sizeof pixels) == 0);
}

/* Every side of the clip: drawing inside a clip equals drawing everything and keeping the clip. */
static void test_clip(void)
{
    static const gfx_rect_t clips[] = {
        {0, 0, 240, 135}, {30, 0, 240, 135}, {0, 0, 61, 135},
        {0, 40, 240, 135}, {0, 0, 240, 47},  {33, 41, 20, 5},
    };
    const char *t = "Wąż jeży się 14:05";
    for (int f = 0; f < FONTS; f++) {
        for (size_t c = 0; c < sizeof clips / sizeof clips[0]; c++) {
            gfx_surface_t s = screen();
            draw(&s, 4, 50, t, GFX_LEFT, -7, fonts[f]);
            memcpy(before, pixels, sizeof pixels);
            s = screen();
            gfx_surface_clip(&s, &clips[c]);
            draw(&s, 4, 50, t, GFX_LEFT, -7, fonts[f]);
            const gfx_rect_t *r = &s.clip;
            int wrong = 0;
            for (int j = 0; j < GFX_H; j++) {
                for (int i = 0; i < GFX_W; i++) {
                    bool in = i >= r->x && i < r->x + r->w && j >= r->y && j < r->y + r->h;
                    int want = before[j * GFX_STRIDE_WHITE4(GFX_W) + i / 2] >> (i & 1) * 4 & 15;
                    wrong += level(i, j) != (in ? want : 0);
                }
            }
            CHECK_EQ(wrong, 0);
        }
    }
}

/* The pen moves in sixteenths without drift. Alignment leaves out the track after the last one. */
static void test_track(void)
{
    const gfx_font_t *f = &gfx_font_clock_44;
    for (int track = -40; track <= 40; track += 7) {
        int w = gfx_text_width(f, "0000000000", 10, track);
        int zero = gfx_text_width(f, "0", 1, 0);
        CHECK_EQ(w, (10 * (zero * 16 + track) + 8) >> 4);
        gfx_surface_t s = screen();
        CHECK_EQ(draw(&s, 0, 100, "0000000000", GFX_LEFT, track, f), w);
    }
    /* Right aligned at x ends where left aligned at x - width + track ends. */
    gfx_surface_t s = screen();
    draw(&s, 200, 100, "12:34", GFX_RIGHT, -23, f);
    memcpy(before, pixels, sizeof pixels);
    int w16 = 0;
    for (const char *c = "12:34"; *c; c++)
        w16 += gfx_text_width(f, c, 1, 0) * 16 - 23;
    s = screen();
    gfx_style_t st = style(f, GFX_LEFT, -23);
    int pen16 = 200 * 16 - (w16 + 23);
    for (const char *c = "12:34"; *c; c++) {
        gfx_text(&s, (pen16 + 8) >> 4, 100, c, 1, &st);
        pen16 += gfx_text_width(f, c, 1, 0) * 16 - 23;
    }
    CHECK(memcmp(before, pixels, sizeof pixels) == 0);
}

static void test_fit(void)
{
    const gfx_font_t *f = &gfx_font_inter_14_500;
    const char *t = "Łódź, Ústí nad Labem, Győr";
    size_t len = strlen(t);
    for (int width = -3; width < 220; width++) {
        size_t n = gfx_text_fit(f, t, len, 3, width);
        CHECK(n <= len);
        CHECK(n == len || (t[n] & 0xc0) != 0x80);
        CHECK(gfx_text_width(f, t, n, 3) <= width || n == 0);
        if (n < len) {
            const char *next = t + n;
            gfx_utf8(&next, t + len);
            CHECK(gfx_text_width(f, t, (size_t)(next - t), 3) > width);
        }
    }
    gfx_style_t st = style(f, GFX_LEFT, 0);
    for (int width = 0; width < 200; width += 9) {
        gfx_surface_t s = screen();
        int w = gfx_text_ellipsis(&s, 0, 50, t, len, width, &st);
        CHECK(w <= width || width < gfx_text_width(f, "…", 3, 0));
    }
}

static const uint8_t *bitmap_of(const gfx_font_t *f, uint32_t c, int part)
{
    for (int r = 0; r < f->range_count; r++) {
        const gfx_range_t *range = &f->ranges[r];
        if (c - range->first < range->count) {
            const gfx_glyph_t *g = &f->glyphs[range->glyph + c - range->first];
            if (part == 0)
                return f->data + g->bitmap;
            return g->mark ? f->data + f->marks[g->mark - 1] : NULL;
        }
    }
    return NULL;
}

/* gfx_blend_row with the coverage of each row, the way every other shape draws. */
static void reference(gfx_surface_t *s, const uint8_t *b, int x, int y, gfx_ink_t ink)
{
    int w = b[0], h = b[1], pitch = (w + 1) / 2;
    uint8_t cover[GFX_GLYPH_W_MAX];
    for (int j = 0; j < h; j++) {
        for (int i = 0; i < w; i++)
            cover[i] = (uint8_t)((b[4 + j * pitch + i / 2] >> (i & 1) * 4 & 15) * 17);
        gfx_blend_row(s, x + (int8_t)b[2], y + (int8_t)b[3] + j, w, cover, ink);
    }
}

static uint32_t rng = 1;

static unsigned next_random(void)
{
    rng = rng * 1664525u + 1013904223u;
    return rng >> 16;
}

/* The fast paths for whole words of 4-bit pixels and for RGB565 give the pixels and dirty columns
 * of gfx_blend_row: every ink level, every x within a word, uniform, patchy and random
 * backgrounds, clips on every side, and a surface whose rows are not whole words. */
static void test_fast(void)
{
    enum { W = 72, H = 80, BYTES = W * H * 2 };
    static const struct {
        const gfx_font_t *font;
        uint32_t c;
    } glyphs[] = {
        {&gfx_font_inter_19_700, 'W'},
        {&gfx_font_inter_19_700, 'g'},
        {&gfx_font_inter_15_500, 0x105},
        {&gfx_font_inter_12_500, 'i'},
        {&gfx_font_clock_62, '8'},
        {&gfx_font_mono_13, '@'},
    };
    static const gfx_rect_t clips[] = {
        {0, 0, W, H}, {27, 0, W, H}, {0, 0, 31, H}, {0, 50, W, H}, {0, 0, W, 58}, {25, 45, 9, 9},
    };
    static _Alignas(4) uint8_t fast[BYTES], slow[BYTES], start[BYTES];
    int wrong = 0, cases = 0;
    for (size_t gi = 0; gi < sizeof glyphs / sizeof glyphs[0]; gi++) {
        char text[4];
        int len = glyphs[gi].c < 0x80 ? 1 : 2;
        text[0] = (char)(len == 1 ? glyphs[gi].c : 0xc0 | glyphs[gi].c >> 6);
        text[1] = (char)(0x80 | (glyphs[gi].c & 63));
        for (int kind = 0; kind < 3; kind++) {
            gfx_format_t format = kind == 2 ? GFX_RGB565 : GFX_WHITE4;
            int width = kind == 1 ? 41 : W;
            for (int bg = 0; bg < 3; bg++) {
                unsigned level = next_random();
                for (int i = 0; i < BYTES; i++) {
                    if (bg == 1 && next_random() % 23 == 0)
                        level = next_random();
                    unsigned v = bg == 2 ? next_random() : level;
                    start[i] = (uint8_t)(format == GFX_WHITE4 && bg < 2 ? (v & 15) * 0x11 : v);
                }
                for (int inks = 0; inks < 17; inks++) {
                    unsigned value = format == GFX_WHITE4 ? (unsigned)inks : next_random();
                    gfx_ink_t ink = {(uint16_t)value, 255};
                    if (inks == 16)
                        ink.alpha = (uint8_t)(next_random() | 1);
                    for (int dx = 0; dx < 16; dx++) {
                        for (size_t ci = 0; ci < sizeof clips / sizeof clips[0]; ci++) {
                            gfx_surface_t a, b;
                            memcpy(fast, start, BYTES);
                            memcpy(slow, start, BYTES);
                            gfx_surface_init(&a, fast, width, H, format);
                            gfx_surface_init(&b, slow, width, H, format);
                            gfx_surface_clip(&a, &clips[ci]);
                            gfx_surface_clip(&b, &clips[ci]);
                            gfx_surface_clean(&a);
                            gfx_surface_clean(&b);
                            gfx_style_t st = {glyphs[gi].font, GFX_LEFT, 0, ink};
                            gfx_text(&a, 16 + dx, 60, text, (size_t)len, &st);
                            for (int part = 0; part < 2; part++) {
                                const uint8_t *bits;
                                if ((bits = bitmap_of(glyphs[gi].font, glyphs[gi].c, part)))
                                    reference(&b, bits, 16 + dx, 60, ink);
                            }
                            cases++;
                            wrong += memcmp(fast, slow, BYTES) != 0 || a.dirty_x0 != b.dirty_x0 ||
                                     a.dirty_x1 != b.dirty_x1;
                        }
                    }
                }
            }
        }
    }
    CHECK(cases > 5000);
    CHECK_EQ(wrong, 0);
}

int main(void)
{
    test_kit();
    test_utf8();
    test_missing();
    test_empty();
    test_long();
    test_clip();
    test_track();
    test_fit();
    test_fast();
    TEST_END();
}
