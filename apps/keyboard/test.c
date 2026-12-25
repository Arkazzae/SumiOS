#include "test.h"
#include <string.h>
#include "stage/stage.h"
extern const os_app_t app_keyboard;
/* The place of a key goes out, whatever the layout of the device makes of it. */
static void key_sends(unsigned code, unsigned held, int mask, int usage)
{
    uint8_t bytes[8];
    stage_key(code, held, OS_PRESS);
    CHECK(stage_report(bytes) == 1);
    CHECK_EQ(bytes[0], mask);
    CHECK_EQ(bytes[2], usage);
    stage_key(code, held, OS_RELEASE);
    CHECK(stage_report(bytes) == 1 && !bytes[2]);
}
static void russian(void)
{
    /* The same rows in both layouts, from the key of 1 to the one of /. */
    static const char *const latin = "qwertyuiop[]asdfghjkl;'zxcvbnm,.`";
    static const char *const small = "йцукенгшщзхъфывапролджэячсмитьбюё";
    static const char *const large = "ЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮЁ";
    static const uint8_t places[] = {20, 26, 8,  21, 23, 28, 24, 12, 18, 19, 47,
                                     48, 4,  22, 7,  9,  10, 11, 13, 14, 15, 51,
                                     52, 29, 27, 6,  25, 5,  17, 16, 54, 55, 53};
    stage_language("ru");
    stage_open(&app_keyboard);
    const char *s = small, *l = large;
    for (int i = 0; i < 33; i++)
        key_sends((unsigned char)latin[i], 0, 0, places[i]);
    for (int i = 0; i < 33; i++) {
        key_sends(gfx_utf8(&s, small + strlen(small)), 0, 0, places[i]);
        key_sends(gfx_utf8(&l, large + strlen(large)), OS_SHIFT, 2, places[i]);
    }
    /* Signs of the Russian layout, on keys of their own. */
    key_sends('.', 0, 0, 56);
    key_sends(',', OS_SHIFT, 2, 56);
    key_sends('"', OS_SHIFT, 2, 31);
    key_sends(0x2116, OS_SHIFT, 2, 32);
    key_sends(';', OS_SHIFT, 2, 33);
    key_sends(':', OS_SHIFT, 2, 35);
    key_sends('?', OS_SHIFT, 2, 36);
    key_sends('/', OS_SHIFT, 2, 49);
    key_sends('5', 0, 0, 34);
    key_sends('c', OS_CTRL, 1, 6);
    key_sends('.', OS_CTRL, 1, 55);
    key_sends('.', 0, 0, 56);
    /* A Latin letter, and they are Latin again. */
    key_sends('a', 0, 0, 4);
    key_sends('.', 0, 0, 55);
    key_sends(',', 0, 0, 54);
    key_sends('"', OS_SHIFT, 2, 52);
    key_sends(':', OS_SHIFT, 2, 51);
    key_sends('?', OS_SHIFT, 2, 56);
    /* The layout becomes known while the dot is down. It goes up all the same. */
    uint8_t bytes[8];
    stage_key('.', 0, OS_PRESS);
    stage_key(0x430, 0, OS_PRESS);
    stage_key('.', 0, OS_RELEASE);
    CHECK(stage_report(bytes) == 1 && !bytes[2] && bytes[3] == 9);
    stage_key(0x430, 0, OS_RELEASE);
    CHECK(stage_report(bytes) == 1 && !bytes[3]);
    stage_close();
}
int main(void)
{
    stage_language("pl");
    stage_peer("Laptop");
    stage_open(&app_keyboard);
    CHECK(stage_typing());
    uint8_t bytes[8];
    stage_key('c', OS_CTRL, OS_PRESS);
    CHECK(stage_report(bytes) == 1 && bytes[0] == 1 && bytes[2] == 6);
    CHECK(stage_picture("type"));
    stage_key('c', OS_CTRL, OS_RELEASE);
    CHECK(stage_report(bytes) == 1 && !bytes[2]);
    stage_press(OS_KEY_TAB, 0);
    stage_tilt(&(os_tilt_t){585, -450, 600});
    stage_wait(42);
    CHECK(stage_report(bytes) == 2 && bytes[1] == 13 && (int8_t)bytes[2] == -10);
    CHECK(stage_picture("mouse"));
    stage_key(' ', 0, OS_PRESS);
    CHECK(stage_report(bytes) == 2 && bytes[0] == 1);
    stage_key(' ', 0, OS_RELEASE);
    stage_turn(1100, 0, -550);
    stage_press('g', 0);
    stage_wait(42);
    CHECK(stage_report(bytes) == 2 && bytes[1] == 5 && bytes[2] == 10);
    stage_press(OS_KEY_TAB, 0);
    stage_press(' ', 0);
    stage_wait(7230);
    CHECK(stage_picture("slides"));
    stage_key(OS_KEY_RIGHT, 0, OS_PRESS);
    CHECK(stage_report(bytes) == 1 && bytes[2] == 79);
    stage_key(OS_KEY_RIGHT, 0, OS_RELEASE);
    stage_press(OS_KEY_TAB, 0);
    stage_key(OS_KEY_ENTER, 0, OS_PRESS);
    CHECK(stage_report(bytes) == 1 && bytes[0] == 1 && bytes[2] == 6);
    stage_close();
    CHECK(stage_report(bytes) == 2 && !bytes[0]);
    russian();
    TEST_END();
}
