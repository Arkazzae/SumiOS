#include "../components/gfx/src/dim.h"
#include "gfx/color.h"
#include "test.h"

static int red(uint16_t c)
{
    return c >> 11;
}

static int green(uint16_t c)
{
    return c >> 5 & 63;
}

static int blue(uint16_t c)
{
    return c & 31;
}

static void greys_have_no_tint(void)
{
    for (int v = 0; v < 256; v++) {
        uint16_t c = gfx_rgb((uint8_t)v, (uint8_t)v, (uint8_t)v);
        CHECK_EQ(red(c), blue(c));
        CHECK_EQ(green(c) >> 1, red(c));
    }
    CHECK_EQ(gfx_grey(0), 0x0000);
    CHECK_EQ(gfx_grey(15), 0xffff);
    for (uint8_t i = 1; i < 16; i++)
        CHECK(red(gfx_grey(i)) > red(gfx_grey((uint8_t)(i - 1))));
}

static void colours_round_to_the_nearest(void)
{
    CHECK_EQ(gfx_rgb(255, 0, 0), 0xf800);
    CHECK_EQ(gfx_rgb(0, 255, 0), 0x07e0);
    CHECK_EQ(gfx_rgb(0, 0, 255), 0x001f);
    for (int v = 0; v < 256; v++) {
        CHECK_EQ(red(gfx_rgb((uint8_t)v, 0, 1)), (int)(v * 31 / 255.0 + 0.5));
        CHECK_EQ(green(gfx_rgb(0, (uint8_t)v, 255)), (int)(v * 63 / 255.0 + 0.5));
    }
}

static void mixing_is_close_and_exact_at_the_ends(void)
{
    srand(1);
    for (int i = 0; i < 20000; i++) {
        uint16_t a = (uint16_t)rand(), b = (uint16_t)rand();
        int t = rand() % 256;
        uint16_t c = gfx_mix565(a, b, (uint8_t)t);
        CHECK_EQ(gfx_mix565(a, b, 0), a);
        CHECK_EQ(gfx_mix565(a, b, 255), b);
        CHECK_EQ(gfx_mix565(a, a, (uint8_t)t), a);
        CHECK(abs(red(c) * 255 - (red(a) * (255 - t) + red(b) * t)) <= 255 * 3 / 2);
        CHECK(abs(green(c) * 255 - (green(a) * (255 - t) + green(b) * t)) <= 255 * 2);
        CHECK(abs(blue(c) * 255 - (blue(a) * (255 - t) + blue(b) * t)) <= 255 * 3 / 2);
    }
}

static void white_over_black_is_grey(void)
{
    for (unsigned level = 0; level < 16; level++)
        CHECK_EQ(gfx_white565(0x0000, level), gfx_grey((uint8_t)level));
    for (unsigned p = 0; p < 65536; p++) {
        CHECK_EQ(gfx_white565((uint16_t)p, 0), p);
        CHECK_EQ(gfx_white565((uint16_t)p, 15), 0xffff);
    }
}

static void scaling_cuts_every_channel(void)
{
    _Alignas(16) uint16_t pixels[256];
    for (unsigned w = 0; w <= 64; w++) {
        for (unsigned base = 0; base < 65536; base += 256) {
            for (unsigned i = 0; i < 256; i++)
                pixels[i] = (uint16_t)(base + i);
            gfx_dim(pixels, 256 / 16, w);
            for (unsigned i = 0; i < 256; i++) {
                uint16_t p = (uint16_t)(base + i), c = pixels[i];
                CHECK_EQ(red(c), red(p) * (int)w >> 6);
                CHECK_EQ(green(c), green(p) * (int)w >> 6);
                CHECK_EQ(blue(c), blue(p) * (int)w >> 6);
            }
        }
    }
}

int main(void)
{
    greys_have_no_tint();
    colours_round_to_the_nearest();
    mixing_is_close_and_exact_at_the_ends();
    white_over_black_is_grey();
    scaling_cuts_every_channel();
    TEST_END();
}
