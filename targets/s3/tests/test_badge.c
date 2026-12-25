/* The word over a picture: the same from any strips, on its sheet, and nothing
 * else of the picture is touched. */
#include <string.h>

#include "../../../tests/test.h"
#include "../badge.h"
#include "gfx/assets.h"
#include "gfx/shape.h"
#include "gfx/text.h"

static uint16_t under(unsigned x, unsigned y)
{
    return (uint16_t)(x * 257 + y * 6007);
}

/* The picture row by row, made of strips of `columns`. */
static void picture(const char *text, unsigned columns, uint16_t out[GFX_H][GFX_W])
{
    _Alignas(16) uint16_t strip[16 * GFX_ROWS];
    for (unsigned x = 0; x < GFX_W; x += columns) {
        for (unsigned i = 0; i < columns; ++i)
            for (unsigned y = 0; y < GFX_ROWS; ++y)
                strip[i * GFX_ROWS + y] = under(x + i, y);
        s3_badge(text, x, columns, strip);
        for (unsigned i = 0; i < columns; ++i) {
            CHECK_EQ(strip[i * GFX_ROWS + GFX_H], under(x + i, GFX_H));
            for (unsigned y = 0; y < GFX_H; ++y)
                out[y][x + i] = strip[i * GFX_ROWS + y];
        }
    }
}

int main(void)
{
    static const char *const words[] = {"LAT", "РУС"};
    static uint16_t narrow[GFX_H][GFX_W], wide[GFX_H][GFX_W];
    static _Alignas(16) uint16_t whole[GFX_H][GFX_W];
    for (int w = 0; w < 2; ++w) {
        picture(words[w], 8, narrow);
        picture(words[w], 16, wide);
        CHECK(!memcmp(narrow, wide, sizeof wide));

        /* As if it were drawn on the whole picture at once. */
        for (unsigned y = 0; y < GFX_H; ++y)
            for (unsigned x = 0; x < GFX_W; ++x)
                whole[y][x] = under(x, y);
        gfx_surface_t s;
        gfx_surface_init(&s, whole, GFX_W, GFX_H, GFX_RGB565);
        gfx_round(&s, &(gfx_round_t){GFX_FX(93), GFX_FX(3), GFX_FX(54), GFX_FX(22), GFX_FX(9)},
                  (gfx_ink_t){0x3186, 255});
        gfx_text(&s, 120, 19, words[w], strlen(words[w]),
                 &(gfx_style_t){&gfx_font_inter_15_600, GFX_CENTER, 0, {0xffff, 255}});
        CHECK(!memcmp(narrow, whole, sizeof whole));

        unsigned white = 0;
        for (unsigned y = 0; y < GFX_H; ++y)
            for (unsigned x = 0; x < GFX_W; ++x) {
                white += narrow[y][x] == 0xffff && under(x, y) != 0xffff;
                if (y < 3 || y >= 25 || x < 93 || x >= 147)
                    CHECK_EQ(narrow[y][x], under(x, y));
            }
        CHECK(white > 30);
        CHECK(gfx_text_width(&gfx_font_inter_15_600, words[w], strlen(words[w]), 0) <= 54 - 2 * 9);
    }
    TEST_END();
}
