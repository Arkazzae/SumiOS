/* The Keyboard and Mouse app over Bluetooth, as the board shows it: the app
 * itself, usb/hid.c between Bluetooth and the port, the board's two sizes of
 * text, and Bluetooth's messages over the app's picture as app_host.c puts
 * them there. A picture of each in both languages. */
#include "common/picture.h"
#include "test.h"
#include "usb_model.h"
#include "../app.h"
#include "../ble/words.c"
#include "../store.h"
#include "../usb/hid.h"
#include "sumios.h"

extern const os_app_t app_keyboard;

/* ---- Stand-ins ---- */

static struct {
    bool off, used, online;
    s3_ble_says_t says;
    unsigned sent;
    uint8_t last[8];
} ble;

bool s3_ble_use(bool on) { return ble.used = on && !ble.off; }
void s3_ble_use_state(os_hid_t *out) { *out = (os_hid_t){.online = ble.used && ble.online, .failed = !ble.used, .code = -1}; }
void s3_ble_use_drop(void) {}
bool s3_ble_use_send(unsigned report, const uint8_t *bytes, size_t size)
{
    if (!ble.used || !ble.online)
        return false;
    CHECK(size == (report == 1 ? 8 : 4));
    memcpy(ble.last, bytes, size);
    ++ble.sent;
    return true;
}
s3_ble_says_t s3_ble_says(void) { return ble.says; }

const char *s3_app_id(void) { return "keyboard"; }
bool s3_app_sushi(void) { return false; }
void s3_app_deny(void) {}
const char *os_language(void) { return s3_preferences()->language; }
void os_typing(bool on) { (void)on; }
bool os_tilt(os_tilt_t *out) { *out = (os_tilt_t){585, -450, 600}; return true; }
const gfx_font_t *os_font(os_font_t font)
{
    return font == OS_FONT_12 || font == OS_FONT_12_BOLD ? &gfx_font_inter_12_600 : &gfx_font_inter_15_600;
}
size_t s3_app_load(const char *id, const char *name, void *data, size_t size)
{
    (void)id, (void)name, (void)data, (void)size;
    return 0;
}
bool s3_app_save(const char *id, const char *name, const void *data, size_t size)
{
    (void)id, (void)name, (void)data, (void)size;
    return true;
}

/* ---- Help ---- */

static _Alignas(16) uint8_t state[OS_MEMORY_MAX];
static int64_t now = 1000000;

static void press(unsigned code, unsigned held, os_key_kind_t kind)
{
    now += 10000;
    CHECK(app_keyboard.key(state, &(os_key_t){(uint16_t)code, (uint8_t)held, kind}, now));
}

static void shows(const char *name)
{
    static uint16_t pixels[GFX_W * GFX_H];
    char path[80];
    gfx_surface_t s;
    now += 50000;
    gfx_surface_init(&s, pixels, GFX_W, GFX_H, GFX_RGB565);
    app_keyboard.draw(state, &s, now);
    s3_ble_cover(&s);
    snprintf(path, sizeof path, "tests/screens/bluetooth-app-%s-%s.png", name, os_language());
    test_failures += !picture_same(path, pixels, GFX_W, GFX_H);
}

static void screens(void)
{
    memset(&ble, 0, sizeof ble);
    usb_model_init();
    memset(state, 0, sizeof state);
    app_keyboard.open(state, now);
    CHECK(ble.used); /* Bluetooth first */
    shows("starts"); /* Nothing is asked while a paired computer may still come back. */
    now += 1200000;
    shows("waits");
    for (s3_ble_says_t what = S3_BLE_SAYS_WIFI; what < S3_BLE_SAYS_UNSAVED; ++what) {
        ble.says = what;
        shows(what == S3_BLE_SAYS_WIFI ? "wifi" : what == S3_BLE_SAYS_GAVE_WAY ? "gave-way" : "not-started");
    }
    ble.says = S3_BLE_SAYS_NOTHING;
    ble.online = true;
    press('c', OS_CTRL, OS_PRESS);
    CHECK(ble.sent && ble.last[0] == 1 && ble.last[2] == 6);
    shows("typing");
    press('c', OS_CTRL, OS_RELEASE);
    CHECK(!ble.last[0] && !ble.last[2]);
    press(OS_KEY_TAB, 0, OS_PRESS);
    press(OS_KEY_TAB, 0, OS_RELEASE);
    shows("mouse");

    /* The other way, and back. */
    press('u', OS_CTRL, OS_PRESS);
    CHECK(!ble.used && s3_hid_pending());
    now += 1200000;
    shows("usb");
    press('u', OS_CTRL, OS_PRESS);
    CHECK(ble.used);
    app_keyboard.close(state);
    CHECK(!ble.used);
    for (uint32_t i = 0; i < 200; ++i)
        s3_hid_step(i);
    CHECK(!s3_hid_pending());

    /* Switched off in Settings: the port only, as without Bluetooth. */
    ble.off = true;
    memset(state, 0, sizeof state);
    app_keyboard.open(state, now);
    CHECK(!ble.used && !s3_hid_pending());
    shows("off");
    app_keyboard.close(state);
}

static os_hid_t link_now(void)
{
    os_hid_t h;
    os_hid_state(&h);
    return h;
}

static void looks(int64_t after)
{
    static uint16_t pixels[GFX_W * GFX_H];
    gfx_surface_t s;
    now += after;
    gfx_surface_init(&s, pixels, GFX_W, GFX_H, GFX_RGB565);
    app_keyboard.draw(state, &s, now);
}

/* The screen locks with a key down. Behind the PIN the app draws nothing and
 * hears only that the key came up. Then it connects again and types nothing. */
static void locks(void)
{
    static uint32_t ms = 1000;
    for (int turn = 0; turn < 8; ++turn) {
        bool usb = turn & 1, later = turn & 2;
        memset(&ble, 0, sizeof ble);
        ble.online = true;
        usb_model_init();
        memset(state, 0, sizeof state);
        app_keyboard.open(state, now);
        looks(50000);
        if (usb) {
            press('u', OS_CTRL, OS_PRESS);
            press('u', OS_CTRL, OS_RELEASE);
            looks(50000);
        }
        CHECK(usb ? s3_hid_pending() : link_now().online);
        press('a', 0, OS_PRESS);
        CHECK(usb || ble.last[2] == 4);
        for (int i = 0; i < 700; ++i) { /* Every turn of the runtime. */
            s3_hid_close();
            s3_hid_step(++ms);
            now += 1000;
            if (i == 300 && !later)
                press('a', 0, OS_RELEASE);
        }
        CHECK(link_now().failed && !s3_hid_pending() && !ble.used && !ble.last[2]);
        unsigned sent = ble.sent;
        if (turn & 4)
            press('b', 0, OS_PRESS); /* Before the first picture. */
        looks(1000);
        CHECK(!link_now().failed && s3_hid_pending() == usb && ble.used == !usb);
        if (later)
            press('a', 0, OS_RELEASE);
        looks(50000);
        CHECK(!ble.last[2] && ble.sent <= sent + 1);
        press('c', 0, OS_PRESS);
        CHECK(usb || (ble.last[2] == 6 && !ble.last[3]));
        app_keyboard.close(state);
        s3_hid_close();
        for (uint32_t i = 0; i < 200; ++i)
            s3_hid_step(++ms);
    }
}

int main(void)
{
    static const char *const languages[] = {"en", "pl"};
    for (unsigned i = 0; i < 2; ++i) {
        s3_preferences_t p = *s3_preferences();
        memcpy(p.language, languages[i], 3);
        CHECK(s3_preferences_apply(p));
        screens();
    }
    locks();
    TEST_END();
}
