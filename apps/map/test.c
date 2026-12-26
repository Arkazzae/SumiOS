#include "test.h"
#include <string.h>
#include "stage/stage.h"
extern const os_app_t app_map;
enum { W = 257, H = 171, ROW = 772 };
static uint8_t bmp[54 + ROW * H] = {'B', 'M',      [10] = 54, [14] = 40, [18] = 1,
                                    1,   [22] = H, [26] = 1,  [28] = 24};
static void little(uint8_t *p, int value)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint32_t)value >> (8 * i);
}

/* Different colors and odd dimensions exercise the offsets and padding of
 * both overviews. Use southern and western coordinates on the info screen. */
static void geo_map(void)
{
    enum { HALF = 388 * 86, QUARTER = 196 * 43 };
    static uint8_t geo[74 + ROW * H + HALF + QUARTER];
    memcpy(geo, bmp, 54);
    little(geo + 2, sizeof geo);
    little(geo + 10, 74);
    little(geo + 22, -H);
    memcpy(geo + 54, "OSM1", 4);
    little(geo + 58, -34008500);
    little(geo + 62, -58012800);
    little(geo + 66, -33991500);
    little(geo + 70, -57987200);
    memcpy(geo + 74, bmp + 54, H * ROW);
    memset(geo + 74 + ROW * H, 255, HALF);
    stage_forget();
    stage_card_in(true);
    stage_bytes("/maps/area.bmp", geo, sizeof geo);
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(400);
    stage_press(OS_KEY_ENTER, 0);
    stage_press('-', 0);
    stage_wait(400);
    CHECK_EQ(stage_pixels()[56 * GFX_W + 150], 0xffff);
    stage_press('-', 0);
    stage_wait(400);
    CHECK_EQ(stage_pixels()[56 * GFX_W + 150], 0);
    stage_press(OS_KEY_RIGHT, 0);
    stage_press('i', 0);
    CHECK(stage_picture("coordinates"));
    stage_press(OS_KEY_ESC, 0);
    stage_press('p', 0);
    stage_press('+', 0);
    stage_press('+', 0);
    stage_wait(400);
    CHECK(stage_picture("overview-pin"));
    stage_close();
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(400);
    CHECK(stage_picture("overview-pin"));
    stage_close();
    for (int i = 0; i < 2; ++i) {
        if (i)
            little(geo + 66, -34008500); /* North equals south. */
        stage_bytes("/maps/area.bmp", geo, i ? sizeof geo : sizeof geo - 1);
        stage_open(&app_map);
        stage_press(OS_KEY_ENTER, 0);
        CHECK(stage_picture("invalid-geo"));
        stage_close();
    }
}

int main(void)
{
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint8_t *p = bmp + 54 + (H - 1 - y) * ROW + x * 3;
            bool street = x % 53 < 5 || y % 41 < 5;
            bool water = x > y + 42 && x < y + 67;
            p[0] = water ? 255 : street ? 240 : 162;
            p[1] = water ? 178 : street ? 248 : 206;
            p[2] = water ? 68 : street ? 248 : 148;
        }
    stage_card_in(true);
    stage_bytes("/maps/demo.bmp", bmp, sizeof bmp);
    stage_bytes("/maps/invalid.bmp", bmp, sizeof bmp - 1);
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(400);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("center"));
    stage_press(OS_KEY_LEFT, 0);
    stage_press('+', 0);
    stage_wait(400);
    CHECK(stage_picture("zoom"));
    stage_close();
    stage_open(&app_map);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(400);
    CHECK(stage_picture("center"));
    stage_press(OS_KEY_ESC, 0);
    stage_press(OS_KEY_DOWN, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK(stage_picture("invalid"));
    stage_close();
    geo_map();
    TEST_END();
}
