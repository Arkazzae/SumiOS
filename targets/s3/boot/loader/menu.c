/* The board's boot menu. The keyboard comes up before the mapped check,
 * so even a short Esc press waits in the controller during the hash. */
#include "menu.h"
#include "screen.h"
#include "../../keys.h"

#ifdef __XTENSA__
static uint32_t cycles(void)
{
    uint32_t n;
    __asm__ volatile ("rsr.ccount %0" : "=a"(n) :: "memory");
    return n;
}
#else
uint32_t cycles(void);
#endif

enum { MS = 40000, BOUNCE_MS = 25 };

static unsigned keypress(keymap_t *keys)
{
    for (unsigned i = 0; i < 2 * S3_KEYS_MOST && s3_keys_waiting(); ++i) {
        os_key_t k;
        if (s3_key_event(keys, 0, &k) && k.kind == OS_PRESS &&
            (k.code == S3_KEY_ESC || k.code == S3_KEY_ENTER || k.code == S3_KEY_UP ||
             k.code == S3_KEY_LEFT || k.code == S3_KEY_DOWN || k.code == S3_KEY_RIGHT))
            return k.code;
    }
    return 0;
}

/* Return only on a real choice, elapsed time or a peripheral failure. A
 * held key cannot move through the menu or launch the selected firmware. */
uint32_t loader_choose(const loader_menu_t *m, uint32_t since)
{
    keymap_t keys = {0};
    unsigned last = m->guest ? MENU_FOURTH : MENU_THIRD;
    bool options = m->guest || m->files, requested = m->starting;
    unsigned state = MENU_HINT, key = s3_keys_boot();
    bool raw = s3_button(), held = raw;
    uint32_t changed = cycles(), next = 0;
    for (;;) {
        uint32_t now = cycles(), ms = (now - since) / MS;
        if (!key)
            key = keypress(&keys);
        if (s3_keys_lost())
            return PICK_HOME;
        if (s3_button() != raw) {
            raw = !raw;
            changed = now;
        } else if (raw != held && now - changed >= BOUNCE_MS * MS) {
            held = raw;
            if (held && state == MENU_HINT && !key)
                key = S3_KEY_ENTER;
        }

        unsigned before = state;
        if (state == MENU_HINT) {
            unsigned limit = options ? MENU_LONG_MS : MENU_SHORT_MS;
            if (key == S3_KEY_ESC || (key == S3_KEY_ENTER && options && !m->starting && !m->returning)) {
                if (m->locked)
                    return PICK_MENU;
                requested = false;
                state = MENU_HOME;
            } else if (m->returning) {
                return PICK_LATER; /* A running guest restarted. No extra wait. */
            } else if (m->starting) {
                state = MENU_WAIT; /* Already requested and unlocked in Settings. */
            } else if (ms >= limit || key == S3_KEY_ENTER) {
                return PICK_HOME;
            } else if (ms >= next) {
                next = ms + 33;
                loader_screen_set(S3_BOOT_READY + (100 - S3_BOOT_READY) * ms / limit);
                if (S3_PANEL_HANDOFF > 100)
                    return PICK_HOME;
            }
        } else if (state == MENU_WAIT) {
            if (key == S3_KEY_ESC) {
                if (m->locked)
                    return PICK_MENU;
                requested = false;
                state = MENU_SECOND;
            } else if (ms >= MENU_CANCEL_MS) {
                return requested ? PICK_LATER : PICK_GUEST;
            }
        } else if (key == S3_KEY_ESC || ms >= MENU_IDLE_MS) {
            return PICK_HOME;
        } else if (key == S3_KEY_ENTER) {
            if (state == MENU_HOME)
                return PICK_HOME;
            if (state == last)
                return PICK_SETTINGS;
            if (state == last - 1)
                return PICK_FILES;
            state = MENU_WAIT;
        } else if ((key == S3_KEY_UP || key == S3_KEY_LEFT) && state > MENU_HOME) {
            --state;
        } else if ((key == S3_KEY_DOWN || key == S3_KEY_RIGHT) && state < last) {
            ++state;
        }
        if (state != before) {
            if (!loader_draw(m, state)) {
                S3_PANEL_HANDOFF = 0;
                return PICK_HOME;
            }
            S3_PANEL_HANDOFF = 100; /* Never paint a piece of the logo over the menu. */
            since = cycles();
        } else if (key && state != MENU_WAIT && state != MENU_HINT) {
            since = now;
        }
        key = 0;
    }
}

uint32_t loader_menu_clock(void)
{
    return cycles();
}
