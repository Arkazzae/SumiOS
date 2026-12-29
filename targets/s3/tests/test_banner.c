/* The sheet over a picture: the same from any strips, in its place, for its
 * time, never beside the badge, and nothing else of the picture is touched. */
#include <string.h>

#include "../badge.h"
#include "../banner.h"
#include "../../../tests/test.h"
#include "common/picture.h"
#include "gfx/assets.h"
#include "gfx/color.h"
#include "gfx/path.h"
#include "gfx/shape.h"
#include "gfx/text.h"

enum { LEFT = 8, RIGHT = 232, TOP = 6, BOTTOM = 52, SECOND = 1000000 };
typedef uint16_t picture_t[GFX_H][GFX_W];

static uint16_t noise(unsigned x, unsigned y)
{
    return (uint16_t)(x * 257 + y * 6007);
}

/* Something an app could show, so that the pictures look like the real thing. */
static uint16_t app(unsigned x, unsigned y)
{
    return gfx_rgb((uint8_t)(40 + x / 2), (uint8_t)(120 + y / 2), (uint8_t)(200 - x / 3));
}

typedef uint16_t under_t(unsigned x, unsigned y);

static void compose(const desktop_t *d, under_t *under, unsigned columns, const char *badge, picture_t out)
{
    _Alignas(16) uint16_t strip[16 * GFX_ROWS];
    for (unsigned x = 0; x < GFX_W; x += columns) {
        for (unsigned i = 0; i < columns; ++i)
            for (unsigned y = 0; y < GFX_ROWS; ++y)
                strip[i * GFX_ROWS + y] = under(x + i, y);
        s3_banner_strip(d, x, columns, strip);
        if (badge)
            s3_badge(badge, x, columns, strip);
        for (unsigned i = 0; i < columns; ++i) {
            CHECK_EQ(strip[i * GFX_ROWS + GFX_H], under(x + i, GFX_H));
            for (unsigned y = 0; y < GFX_H; ++y)
                out[y][x + i] = strip[i * GFX_ROWS + y];
        }
    }
}

static void approve(const char *name, const desktop_t *d, const char *badge)
{
    static picture_t shown;
    char path[64];
    compose(d, app, 16, badge, shown);
    snprintf(path, sizeof path, "tests/screens/banner-%s.png", name);
    CHECK(picture_same(path, *shown, GFX_W, GFX_H));
}

static unsigned apart(uint16_t a, uint16_t b)
{
    int r = (a >> 11) - (b >> 11), g = (a >> 5 & 63) - (b >> 5 & 63), v = (a & 31) - (b & 31);
    r = r < 0 ? -r : r;
    g = g < 0 ? -g / 2 : g / 2;
    v = v < 0 ? -v : v;
    return (unsigned)(r > g ? r > v ? r : v : g > v ? g : v);
}

static void placed(void)
{
    static picture_t narrow, wide;
    static _Alignas(16) picture_t whole;
    desktop_t d = {.now = 5 * SECOND};
    s3_banner(&d, gfx_icon_camera.data, "Screenshot saved", "2026-12-29-140533.png");
    compose(&d, noise, 8, NULL, narrow);
    compose(&d, noise, 16, NULL, wide);
    CHECK(!memcmp(narrow, wide, sizeof wide));

    /* As if it were drawn on the whole picture at once. An outline is rounded
     * a little differently where a piece ends. */
    for (unsigned y = 0; y < GFX_H; ++y)
        for (unsigned x = 0; x < GFX_W; ++x)
            whole[y][x] = noise(x, y);
    gfx_surface_t s;
    gfx_surface_init(&s, whole, GFX_W, GFX_H, GFX_RGB565);
    gfx_round(&s, &(gfx_round_t){GFX_FX(8), GFX_FX(6), GFX_FX(224), GFX_FX(46), GFX_FX(14)}, (gfx_ink_t){gfx_grey(3), 255});
    gfx_round(&s, &(gfx_round_t){GFX_FX(14), GFX_FX(12), GFX_FX(34), GFX_FX(34), GFX_FX(8)}, (gfx_ink_t){0, 255});
    gfx_icon(&s, &gfx_icon_camera, GFX_FX(31), GFX_FX(29), GFX_FX(20), (gfx_ink_t){0xffff, 255});
    gfx_text(&s, 56, 25, "Screenshot saved", 16, &(gfx_style_t){&gfx_font_inter_15_600, GFX_LEFT, 0, {0xffff, 255}});
    gfx_text(&s, 56, 42, "2026-12-29-140533.png", 21,
             &(gfx_style_t){&gfx_font_inter_14_500, GFX_LEFT, 0, {gfx_grey(11), 255}});
    for (unsigned y = 0; y < GFX_H; ++y)
        for (unsigned x = 0; x < GFX_W; ++x) {
            bool icon = x >= 21 && x < 41 && y >= 19 && y < 39;
            if (icon)
                CHECK(apart(narrow[y][x], whole[y][x]) <= 1);
            else
                CHECK_EQ(narrow[y][x], whole[y][x]);
            if (x < LEFT || x >= RIGHT || y < TOP || y >= BOTTOM)
                CHECK_EQ(narrow[y][x], noise(x, y));
        }
}

static void timed(void)
{
    static picture_t shown, bare;
    desktop_t d = {.now = 0};
    compose(&d, noise, 16, NULL, bare); /* Before the first one. */
    for (unsigned y = 0; y < GFX_H; ++y)
        for (unsigned x = 0; x < GFX_W; ++x)
            CHECK_EQ(bare[y][x], noise(x, y));
    s3_banner(&d, NULL, "One", NULL);
    d.now = 4 * SECOND - 1;
    compose(&d, noise, 16, NULL, shown);
    CHECK(memcmp(shown, bare, sizeof bare));
    s3_banner(&d, NULL, "Two", NULL); /* The time begins again. */
    d.now += 4 * SECOND - 1;
    compose(&d, noise, 16, NULL, shown);
    CHECK(memcmp(shown, bare, sizeof bare));
    /* The badge of the layout has the place for itself, then the sheet is back. */
    d.layout_until = d.now + 1;
    compose(&d, noise, 16, NULL, shown);
    CHECK(!memcmp(shown, bare, sizeof bare));
    d.layout_until = 0;
    compose(&d, noise, 16, NULL, shown);
    CHECK(memcmp(shown, bare, sizeof bare));
    ++d.now;
    compose(&d, noise, 16, NULL, shown);
    CHECK(!memcmp(shown, bare, sizeof bare));
}

/* 47 bytes at most, and never half a character. */
static void cut(void)
{
    char text[80];
    desktop_t d = {0};
    memset(text, 'a', sizeof text);
    text[47] = 0;
    s3_banner(&d, NULL, text, NULL);
    CHECK(!strcmp(d.banner.title, text) && !*d.banner.line);
    text[47] = 'a';
    text[79] = 0;
    s3_banner(&d, NULL, NULL, text);
    CHECK(!*d.banner.title);
    CHECK_EQ(strlen(d.banner.line), 47);
    static const char *const letters[] = {"ł", "ж", "€"};
    for (unsigned i = 0; i < 3; ++i) {
        size_t n = strlen(letters[i]);
        for (size_t at = 47 - n; at <= 47; ++at) {
            memset(text, 'a', sizeof text);
            memcpy(text + at, letters[i], n);
            text[60] = 0;
            s3_banner(&d, NULL, text, text);
            CHECK_EQ(strlen(d.banner.title), at + n <= 47 ? 47 : at);
            CHECK(!strcmp(d.banner.title, d.banner.line));
        }
    }
    s3_banner(&d, NULL, "Short", "x"); /* Nothing of the one before is left. */
    CHECK(!strcmp(d.banner.title, "Short") && !d.banner.title[46] && !strcmp(d.banner.line, "x"));
}

int main(void)
{
    placed();
    timed();
    cut();
    desktop_t d = {.now = SECOND};
    s3_banner(&d, gfx_icon_camera.data, "Zapisano zrzut ekranu", "2026-12-29-140533.png");
    approve("line", &d, NULL);
    d.layout_until = 2 * SECOND;
    approve("badge", &d, "LAT");
    d.layout_until = 0;
    s3_banner(&d, gfx_icon_timer.data, "Żółw liczył źdźbła trawy na łące", "Gęś, ćma i jeż poszły spać już o ósmej");
    approve("long", &d, NULL);
    s3_banner(&d, gfx_icon_battery.data, "Battery at 15%", NULL);
    approve("title", &d, NULL);
    s3_banner(&d, NULL, "Без значка", "Только заголовок и строка");
    approve("no-icon", &d, NULL);
    TEST_END();
}
