#include "gfx/palette.h"

#include <math.h>
#include <string.h>

#include "gfx/color.h"
#include "test.h"

static uint16_t pixels[96 * 96];
static const gfx_image_t picture = {pixels, 96, 96, 96};

static double linear(int c)
{
    double v = c / 255.0;
    return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
}

static double luminance(const uint8_t c[3])
{
    return 0.2126 * linear(c[0]) + 0.7152 * linear(c[1]) + 0.0722 * linear(c[2]);
}

static double hue(const uint8_t c[3])
{
    double r = c[0], g = c[1], b = c[2], hi = fmax(r, fmax(g, b)), d = hi - fmin(r, fmin(g, b));
    if (!d)
        return 0;
    double h = hi == r ? fmod((g - b) / d + 6, 6) : hi == g ? (b - r) / d + 2 : (r - g) / d + 4;
    return h * 60;
}

/* What docs/design.md promises of every background. */
static void keeps_the_rules(const gfx_backdrop_t *b)
{
    for (int y = 0; y < 3; y++) {
        for (int x = 0; x < 5; x++) {
            const uint8_t *c = b->rgb[y][x];
            CHECK(1.05 / (luminance(c) + 0.05) >= 7);
            if (y)
                CHECK(luminance(c) <= luminance(b->rgb[y - 1][x]));
        }
    }
    const uint8_t *left = b->rgb[0][0], *right = b->rgb[0][4];
    if (left[0] != left[1] || left[1] != left[2]) {
        double turn = fabs(fmod(hue(right) - hue(left) + 540, 360) - 180);
        CHECK(turn <= 45);
    }
}

static void random_pictures_keep_the_rules(void)
{
    srand(11);
    for (int k = 0; k < 300; k++) {
        uint16_t a = (uint16_t)rand(), b = (uint16_t)rand();
        for (int i = 0; i < 96 * 96; i++) {
            int x = i % 96, y = i / 96;
            switch (k % 5) {
            case 0:
                pixels[i] = (uint16_t)rand();
                break;
            case 1:
                pixels[i] = a;
                break;
            case 2:
                pixels[i] = x < 30 + k % 40 ? a : b;
                break;
            case 3:
                pixels[i] = gfx_mix565(a, b, (uint8_t)(x * 255 / 95));
                break;
            default:
                pixels[i] = (x / 6 + y / 9) % 3 ? a : b ^ (uint16_t)(y << 3);
                break;
            }
        }
        gfx_backdrop_t back;
        gfx_palette(&picture, &back);
        keeps_the_rules(&back);
    }
    for (unsigned c = 0; c < 65536; c += 13) {
        gfx_backdrop_t back;
        gfx_palette_colour((uint16_t)c, &back);
        keeps_the_rules(&back);
    }
}

static bool grey(const gfx_backdrop_t *b)
{
    for (int i = 0; i < 15; i++) {
        const uint8_t *c = b->rgb[i / 5][i % 5];
        if (c[0] != c[1] || c[1] != c[2])
            return false;
    }
    return true;
}

static void black_and_white_gives_grey(void)
{
    for (int i = 0; i < 96 * 96; i++)
        pixels[i] = (i / 96 + i % 96) % 7 < 3 ? 0xffff : gfx_grey((uint8_t)(i % 16));
    gfx_backdrop_t b;
    gfx_palette(&picture, &b);
    CHECK(grey(&b));
    CHECK(b.rgb[0][0][0] > 0);
    gfx_palette_colour(gfx_grey(9), &b);
    CHECK(grey(&b));
    gfx_palette_colour(gfx_rgb(0xff, 0x8a, 0), &b);
    CHECK(fabs(hue(b.rgb[0][0]) - 32) < 4);
    CHECK(fabs(hue(b.rgb[2][4]) - 32) < 4);
}

/* Two covers of the design and the backgrounds the design kit made from their originals. */
static void covers_match_the_design(void)
{
    FILE *f = fopen("tests/data/palette.ref", "rb");
    CHECK(f != NULL);
    for (int k = 0; f && k < 2; k++) {
        gfx_backdrop_t want, got;
        CHECK_EQ(fread(pixels, 2, 96 * 96, f), 96 * 96);
        CHECK_EQ(fread(&want, 1, 45, f), 45);
        gfx_palette(&picture, &got);
        for (int i = 0; i < 45; i++)
            CHECK(abs(((uint8_t *)&got)[i] - ((uint8_t *)&want)[i]) <= 9);
        gfx_backdrop_t again;
        gfx_palette(&picture, &again);
        CHECK(!memcmp(&got, &again, sizeof got));
    }
    if (f)
        fclose(f);
}

/* A picture as bright as the background would be keeps its edge visible. */
static void dark_edge_lowers_the_background(void)
{
    gfx_backdrop_t bright, dark;
    for (int i = 0; i < 96 * 96; i++)
        pixels[i] = gfx_rgb(0xff, 0xd6, 0x0a);
    gfx_palette(&picture, &bright);
    const uint8_t *c = bright.rgb[0][0];
    for (int i = 0; i < 96 * 96; i++)
        if (i % 96 < 14 || i % 96 >= 82 || i / 96 < 14 || i / 96 >= 82)
            pixels[i] = gfx_rgb(c[0], c[1], c[2]);
    gfx_palette(&picture, &dark);
    CHECK(luminance(dark.rgb[0][0]) < luminance(bright.rgb[0][0]) * 0.6);
}

int main(void)
{
    random_pictures_keep_the_rules();
    black_and_white_gives_grey();
    covers_match_the_design();
    dark_edge_lowers_the_background();
    TEST_END();
}
