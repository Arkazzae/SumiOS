#include <string.h>

#include "common/picture.h"
#include "gfx/number.h"
#include "gfx/surface.h"
#include "test.h"

static uint16_t pixels[GFX_W * GFX_H];
static gfx_surface_t screen;

static gfx_fx_t put(int x, int y, const char *text, int size, gfx_align_t align, bool steady)
{
    gfx_number_style_t style = {GFX_FX(size), align, steady, {0xFFFF, 255}};
    return gfx_number(&screen, GFX_FX(x), GFX_FX(y), text, &style);
}

static void test_picture(void)
{
    gfx_clear(&screen, 0);
    put(4, 26, "0123456789", 26, GFX_LEFT, false);
    put(236, 26, "1.5E+9", 26, GFX_RIGHT, false);
    put(4, 66, "12:34", 36, GFX_LEFT, true);
    put(236, 66, "−1,024.8", 36, GFX_RIGHT, false);
    put(120, 128, "−21°", 72, GFX_CENTER, false);
    CHECK(picture_same("tests/data/number.png", pixels, GFX_W, GFX_H));
}

static void test_width(void)
{
    const gfx_fx_t size = GFX_FX(48);
    CHECK_EQ(gfx_number_width("", size, false), 0);
    CHECK_EQ(gfx_number_width("abc", size, false), 0);
    CHECK_EQ(gfx_number_width("1a2", size, false), gfx_number_width("12", size, false));
    CHECK_EQ(gfx_number_width("-5", size, false), gfx_number_width("−5", size, false));

    /* Steady digits are all as wide as the widest, others are not. */
    char digit[2] = "0";
    gfx_fx_t widest = gfx_number_width("0", size, true);
    for (digit[0] = '0'; digit[0] <= '9'; digit[0]++) {
        CHECK(abs((int)(gfx_number_width(digit, size, true) - widest)) <= 1);
        CHECK(gfx_number_width(digit, size, false) <= widest + 1);
    }
    CHECK(gfx_number_width("1", size, false) < widest);

    gfx_clear(&screen, 0);
    CHECK_EQ(put(10, 60, "12:34", 48, GFX_LEFT, true), gfx_number_width("12:34", size, true));
}

/* Outside the screen nothing is drawn, across its edge only the part inside. */
static void test_edges(void)
{
    static uint16_t empty[GFX_W * GFX_H];
    gfx_clear(&screen, 0);
    put(-500, 60, "88", 84, GFX_LEFT, false);
    put(400, 60, "88", 84, GFX_LEFT, false);
    put(60, -20, "88", 84, GFX_LEFT, false);
    put(60, 400, "88", 84, GFX_LEFT, false);
    CHECK(!memcmp(pixels, empty, sizeof pixels));
    put(-20, 20, "88", 84, GFX_LEFT, false);
    put(250, 150, "88", 84, GFX_RIGHT, false);
    CHECK(memcmp(pixels, empty, sizeof pixels));
}

int main(void)
{
    gfx_surface_init(&screen, pixels, GFX_W, GFX_H, GFX_RGB565);
    test_picture();
    test_width();
    test_edges();
    TEST_END();
}
