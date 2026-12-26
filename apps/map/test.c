#include "test.h"
#include "stage/stage.h"
extern const os_app_t app_map;
enum { W = 257, H = 171, ROW = 772 };
static uint8_t bmp[54 + ROW * H] = {'B', 'M',      [10] = 54, [14] = 40, [18] = 1,
                                    1,   [22] = H, [26] = 1,  [28] = 24};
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
    TEST_END();
}
