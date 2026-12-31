#include "window.h"
#include "system.h"
#include "../boot/loader/pick.h"
#include "../boot/loader/trial.h"
#include "../boot/loader/screen.h"
#include "../clock.h"
#include "../home.h"
#include "../keys.h"
#include "../panel.h"
#include "../preferences.h"
#include "../scheduler.h"
#include "../show.h"

/* The shared shell is also linked to diagnostics without the extension in start.S. */
__attribute__((weak)) volatile uint32_t s3_boot_pick;

enum { HINT_MS = 1500, WINDOW_MS = 2000, FRAME_MS = 33, BOUNCE_MS = 25 };

#ifdef __XTENSA__
static inline uint32_t s3_start_cycles(void)
{
    uint32_t now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now) :: "memory");
    return now;
}

/* An image with keys of its own has no queue from before its start. */
__attribute__((weak)) uint16_t s3_keys_boot(void) { return 0; }
#endif

/* A press during panel setup waits in the keyboard's queue. G0 held since
 * the start has to be let go first. */
static uint16_t window(desktop_t *d, uint32_t duration)
{
    s3_clock_t clock = {.boundary = s3_start_cycles()};
    keymap_t keys = {0};
    os_key_t key;
    bool raw = s3_button(), held = raw;
    uint32_t since = 0, next = 0;
    for (;;) {
        uint32_t now = s3_clock_update(&clock, s3_start_cycles(), s3_ticks_us * 1000u);
        for (unsigned i = 0; i < 2 * S3_KEYS_MOST && s3_keys_waiting(); ++i) {
            if (s3_key_event(&keys, now * INT64_C(1000), &key) && key.kind == OS_PRESS &&
                (key.code == S3_KEY_ESC || key.code == S3_KEY_ENTER))
                return key.code;
        }
        if (s3_button() != raw) {
            raw = !raw;
            since = now;
        } else if (held != raw && now - since >= BOUNCE_MS) {
            held = raw;
            if (held)
                return S3_KEY_ENTER;
        }
        if (now >= duration)
            return 0;
        if (now < next)
            continue;
        next = now + FRAME_MS;
        /* The panel's failure is the first picture's to report. */
        const ui_frac_t start = S3_BOOT_READY * UI_ONE / 100;
        s3_home_boot(start + (ui_frac_t)(now * (UI_ONE - start) / duration), true);
        if (!s3_show(d))
            return 0;
        s3_panel_light(s3_brightness());
    }
}

/* Do not let a boot key open a tile or dismiss the menu it just requested.
 * What is still held comes as a release or not at all. */
static void forget_keys(void)
{
    keymap_t keys = {0};
    os_key_t key;
    for (unsigned i = 0; i < 2 * S3_KEYS_MOST && s3_keys_waiting(); ++i)
        s3_key_event(&keys, 0, &key);
}

static s3_next_t decide(desktop_t *d)
{
    uint32_t pick = s3_boot_pick;
    s3_boot_pick = PICK_LATER;
    guest_note_t note;
    guest_note_load(&note);
    s3_start_t facts = {
        .guest = s3_guest_here(), .files = note.flags & GUEST_NOTE_FILES, .keyboard = d->keyboard,
        .key = s3_keys_boot(), .trial = OTA_RUNNING->state == OTA_TRIAL,
        .setup = !d->shell || s3_home_editing(), .back = s3_guest_back(),
    };
    s3_next_t next = s3_start_next(&facts);
    /* The loader has already offered the shortcut. Today's setup and
     * recovery still win, even if a key arrived on the way here. */
    if (facts.keyboard && !facts.trial && !facts.setup && next != START_BACK) {
        switch (pick) {
        case PICK_MENU: return START_MENU;
        case PICK_FILES: return START_FILES;
        case PICK_SETTINGS: return START_SETTINGS;
        case PICK_HOME: case PICK_GUEST: return START_SYSTEM;
        }
    }
    if (next != START_WINDOW)
        return next;
    s3_watchdog_progress(); /* The loader's, which waits for the desktop. */
    facts.key = window(d, facts.guest || facts.files ? WINDOW_MS : HINT_MS);
    return facts.key ? s3_start_next(&facts) : START_SYSTEM;
}

s3_next_t s3_start_screen(desktop_t *d)
{
    s3_next_t next = decide(d);
    if (d->keyboard)
        forget_keys();
    return next;
}
