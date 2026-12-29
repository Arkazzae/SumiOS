#include "stage/stage.h"
#include "test.h"
#include "words.h"
#include <string.h>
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
    const unsigned both = OS_SHIFT | OS_CYRILLIC;
    key_sends('.', OS_CYRILLIC, 0, 56);
    key_sends(',', both, 2, 56);
    key_sends('"', both, 2, 31);
    key_sends(0x2116, both, 2, 32);
    key_sends(';', both, 2, 33);
    key_sends('%', both, 2, 34);
    key_sends(':', both, 2, 35);
    key_sends('?', both, 2, 36);
    key_sends('/', both, 2, 49);
    key_sends('5', 0, 0, 34);
    key_sends('c', OS_CTRL, 1, 6);
    key_sends('.', OS_CTRL, 1, 55);
    /* The same signs from the Latin layout. */
    key_sends('.', 0, 0, 55);
    key_sends(',', 0, 0, 54);
    key_sends('"', OS_SHIFT, 2, 52);
    key_sends(':', OS_SHIFT, 2, 51);
    key_sends('?', OS_SHIFT, 2, 56);
    stage_close();
}
/* Until a computer is there. A paired one takes a moment to come back, and nothing is asked then.
 */
static void alone(const char *l)
{
    stage_language(l);
    stage_peer("");
    stage_open(&app_keyboard);
    CHECK(pictured("starting", l));
    stage_press('a', 0); /* Not sent, and no reason to say so yet. */
    stage_wait(1100);
    CHECK(pictured("starting", l));
    stage_wait(200);
    CHECK(pictured("pair", l));
    stage_press('a', 0);
    CHECK(pictured("pair", l));
    stage_press('u', OS_CTRL);
    stage_wait(1000);
    CHECK(pictured("starting-usb", l));
    stage_wait(300);
    CHECK(pictured("usb", l));
    stage_press('u', OS_CTRL);
    CHECK(pictured("starting", l));
    stage_wait(300);
    stage_peer("Laptop"); /* It is back in time: the request was never on the screen. */
    stage_wait(200);
    stage_peer("");
    stage_close();
    /* No Bluetooth and no USB for this one. */
    stage_id("level");
    stage_open(&app_keyboard);
    CHECK(pictured("wired", l));
    stage_press('u', OS_CTRL);
    CHECK(pictured("no-usb", l));
    stage_close();
    stage_id(NULL);
}
/* The lock is in front: no picture, and the system has closed the connection. */
static bool covered;
static int64_t draw_if_seen(void *app, gfx_surface_t *s, int64_t now)
{
    return covered ? now + 100000 : app_keyboard.draw(app, s, now);
}
static bool sent(const char *usages)
{
    uint8_t r[8];
    bool same = true;
    for (; *usages; usages++)
        same = same && stage_hid_next(r) && r[2] == (*usages == '-' ? 0 : *usages - 'a' + 4);
    return same && !stage_hid_next(r);
}
static void locks(void)
{
    uint8_t r[8];
    os_hid_t state;
    os_app_t seen = app_keyboard;
    seen.draw = draw_if_seen;
    stage_language("en");
    for (int turn = 0; turn < 8; turn++) {
        bool usb = turn & 1, back = turn & 2;
        stage_peer("Laptop");
        stage_open(&seen);
        if (usb)
            stage_press('u', OS_CTRL);
        stage_wait(300);
        while (stage_hid_next(r))
            ;
        stage_key('a', 0, OS_PRESS);
        covered = true;
        os_hid(OS_HID_OFF);
        CHECK(sent("a-"));
        if (turn & 4)
            stage_key('a', 0, OS_RELEASE);
        if (!back)
            stage_peer("");
        stage_wait(turn > 3 ? 600 : 5000);
        os_hid_state(&state);
        CHECK(state.failed);
        covered = false;
        stage_wait(200);
        os_hid_state(&state);
        CHECK(!state.failed && state.online == back);
        if (!back) {
            stage_wait(1500);
            stage_peer("Laptop");
            stage_wait(300);
        }
        if (!(turn & 4))
            stage_key('a', 0, OS_RELEASE);
        while (stage_hid_next(r))
            CHECK(!r[2]);
        stage_press('b', 0);
        CHECK(sent("b-"));
        stage_close();
        while (stage_hid_next(r))
            ;
    }
    /* Bluetooth is off in Settings: the way out is still what it says. */
    stage_hid_ways(false, true);
    stage_open(&seen);
    covered = true;
    stage_wait(1000);
    covered = false;
    stage_wait(200);
    os_hid_state(&state);
    CHECK(state.failed);
    stage_press('u', OS_CTRL);
    stage_wait(100);
    os_hid_state(&state);
    CHECK(state.online);
    /* And the port is taken when the PIN has been typed. */
    covered = true;
    os_hid(OS_HID_OFF);
    stage_hid_ways(false, false);
    stage_wait(1000);
    covered = false;
    stage_wait(200);
    os_hid_state(&state);
    CHECK(state.failed);
    stage_close();
    stage_hid_ways(true, true);
}

/* The texts at fixed places have room there in every language. */
static void words(void)
{
    static const text_place_t places[] = {
        {TEXT_KEYBOARD, OS_FONT_19_BOLD, 190, 0},
        {TEXT_USB, OS_FONT_17_BOLD, 116, 2},
        {TEXT_USB_OFF, OS_FONT_17_BOLD, 116, 2},
        {TEXT_WIRED, OS_FONT_17_BOLD, 116, 2},
        {TEXT_PAIR, OS_FONT_17_BOLD, 116, 2},
        {TEXT_TOGGLE, OS_FONT_14, 116, 2},
        {TEXT_TO_BT, OS_FONT_14, 116, 2},
        {TEXT_TO_USB, OS_FONT_14, 116, 2},
        {TEXT_SEND, OS_FONT_17_BOLD, 116, 2},
        {TEXT_HINT, OS_FONT_12, 216, 0},
        {TEXT_MOUSE, OS_FONT_19_BOLD, 190, 0},
        {TEXT_PRESENT, OS_FONT_19_BOLD, 190, 0},
        {TEXT_SHORTCUTS, OS_FONT_19_BOLD, 190, 0},
        {TEXT_TALK, OS_FONT_14, 216, 0},
        {TEXT_COPY, OS_FONT_15_BOLD, 140, 0},
        {TEXT_PASTE, OS_FONT_15_BOLD, 140, 0},
        {TEXT_UNDO, OS_FONT_15_BOLD, 140, 0},
        {TEXT_ALL, OS_FONT_15_BOLD, 140, 0},
    };
    WORDS_FIT(places);
    both_fit(TEXT_GYRO, OS_FONT_12, TEXT_CLICK, OS_FONT_12, 216);
    both_fit(TEXT_MOVE, OS_FONT_12, TEXT_CLICK, OS_FONT_12, 216);
}

int main(void)
{
    alone("pl");
    for (int i = 0; i < LANGUAGES; i++)
        alone(languages[i]);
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
    locks();
    words();
    TEST_END();
}
