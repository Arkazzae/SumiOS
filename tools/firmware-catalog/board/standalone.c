/* Standalone pre-desktop picker. Reports an intent to the test harness.
 * No flash, SD, network or firmware execution. */
#include "boot/loader/screen.h"
#include "keys.h"
#include "panel.h"
#include "quick.h"
#include "quick_draw.h"
#include "usb.h"

static _Alignas(16) uint16_t boot_image[240 * 135 * 5 / 4]; /* Existing loader staging scratch. */
static unsigned ticks(void)
{
    unsigned v;
    __asm__ volatile("rsr.ccount %0" : "=a"(v));
    return v;
}

static int read_key(keymap_t *map, int64_t us)
{
    os_key_t k = {0};
    for (unsigned i = 0; i < S3_KEYS_MOST; ++i) {
        if (s3_key_event(map, us, &k) && k.kind == OS_PRESS) {
            switch (k.code) {
            case S3_KEY_ENTER:
                return Q_ENTER;
            case S3_KEY_ESC:
                return Q_ESC;
            case S3_KEY_UP:
            case S3_KEY_LEFT:
                return Q_UP;
            case S3_KEY_DOWN:
            case S3_KEY_RIGHT:
                return Q_DOWN;
            }
        }
        if (!s3_keys_waiting())
            break;
    }
    return Q_NONE;
}

#ifdef QUICK_WALK
/* Scripted keys are compiled into the test image, never accepted over USB. */
static const uint8_t routes[][9] = {{Q_ESC, Q_DOWN, Q_ENTER, Q_ESC, Q_DOWN, Q_ENTER},
                                    {Q_ESC, Q_DOWN, Q_DOWN, Q_ENTER},
                                    {Q_ESC, Q_DOWN, Q_ENTER},
                                    {0}};
static const uint8_t goals[] = {Q_FILES, Q_SETTINGS, Q_GUEST, Q_HOME};
static unsigned route, step;
static bool verify_panel(int state)
{
    uint32_t v = 1;
    if (!s3_panel_read(1, 1, &v) || v)
        return false;
    if (state == Q_LOGO)
        return s3_panel_read(63, 45, &v) && v == 0xfcfcfc;
    if (state >= Q_MAIN && state <= Q_FOURTH)
        return s3_panel_read(51, 42 + (state - Q_MAIN) * 26, &v) && v == 0xfcfcfc;
    return true;
}
#endif

static int choose(int facts)
{
    const bool guest = (facts & Q_HAS_GUEST) && !(facts & Q_SLOT_B);
    keymap_t map = {0};
    unsigned unit = s3_ticks_us * 1000u;
    unsigned stamp = ticks(), since = stamp, previous = stamp, next = 0;
    int64_t elapsed = 0;
    int state = Q_LOGO;
    int key = s3_keys_boot() == S3_KEY_ESC     ? Q_ESC
              : s3_keys_boot() == S3_KEY_ENTER ? Q_ENTER
                                               : Q_NONE;
    for (;;) {
        s3_ram_progress();
        unsigned now = ticks();
        elapsed += (unsigned)(now - previous);
        previous = now;
        if ((unsigned)(now - stamp) < 3 * unit)
            continue;
        stamp = now;
        unsigned ms = (now - since) / unit;
        unsigned limit = state == Q_LOGO ? (guest ? 2000 : 1500) : state == Q_ARMED ? 950 : 10000;
        if (state == Q_LOGO && ms >= next) {
            loader_screen_set(ms * 100 / limit);
            next = ms + 33;
        }
        if (!key)
            key = read_key(&map, elapsed / s3_ticks_us);
#ifdef QUICK_WALK
        if (key)
            return -1; /* A real key stops the scripted test. */
        if (ms >= (state == Q_LOGO ? 740 : 450) && step < sizeof routes[0]) {
            key = routes[route][step];
            if (key)
                step++;
        }
#endif
        if (!key && ms >= limit)
            key = Q_TIMEOUT;
        if (!key)
            continue;
        int new_state = quick_step(state, key, facts);
        key = Q_NONE;
        if (new_state >= Q_HOME)
            return new_state;
        if (state != new_state) {
            state = new_state;
            if (!quick_draw(boot_image, state, guest))
                return -1;
#ifdef QUICK_WALK
            if (!verify_panel(state))
                return -1;
#endif
            if (state == Q_ARMED)
                usb_send("@cancel-window\n");
            else
                usb_send("@menu\n");
        }
        if (state != Q_LOGO)
            since = ticks();
    }
}

static int once(bool guest, unsigned entry)
{
    loader_screen_begin(boot_image);
    unsigned logo = (ticks() - entry) / s3_ticks_us;
    if (loader_screen_percent() != 0 || !s3_keys_init())
        return -1;
    if (!quick_draw(boot_image, Q_LOGO, guest))
        return -1;
#ifdef QUICK_WALK
    if (!verify_panel(Q_LOGO))
        return -1;
#endif
    char line[] = "@logo-us 00000000\n";
    for (int i = 0; i < 8; i++)
        line[9 + i] = "0123456789abcdef"[logo >> (28 - i * 4) & 15];
    usb_send(line);
    /* In this RAM-only example, guest presence is a simulated fact. */
    return choose(Q_KEYBOARD | (guest ? Q_HAS_GUEST : 0));
}

static bool result(int action)
{
    switch (action) {
    case Q_HOME:
        usb_send("@home\n");
        return true;
    case Q_FILES:
        usb_send("@files\n");
        return true;
    case Q_GUEST:
        usb_send("@guest-intent\n");
        return true;
    case Q_SETTINGS:
        usb_send("@settings\n");
        return true;
    default:
        usb_send("!navigation\n");
        return false;
    }
}

void probe(unsigned entry)
{
    if (s3_clock_start() != 40) {
        usb_send("!clock\n");
        return;
    }
#ifdef QUICK_WALK
    for (route = 0; route < sizeof goals; route++) {
        step = 0;
        int action = once(route == 0 || route == 2, entry);
        if (!result(action) || action != goals[route]) {
            usb_send("!navigation\n");
            return;
        }
        entry = ticks();
    }
#else
    if (!result(once(true, entry)))
        return;
#endif
    usb_send("@done\n");
}
