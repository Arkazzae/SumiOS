/* Only the packaged second stage. The primary reloads these settings
 * itself. No recovery, flash writes, card access or PIN entry here. */
#include "menu.h"
#include "screen.h"
#include "trial.h"
#include "../../flash.h"
#include "../../guest/choose.h"
#include "../../guest/install.h"
#include "../../keys.h"
#include "../../lock.h"
#include "../../store.h"
#include <string.h>

extern int rom_read(uint32_t offset, uint32_t *buffer, int32_t bytes);
static bool read_at(uint32_t at, void *out, unsigned n)
{
    return !rom_read(at, out, n);
}

bool s3_flash_read(unsigned offset, void *data, unsigned size)
{
    return offset < S3_VOLUME && size <= S3_VOLUME - offset &&
           read_at(0x10000 + offset, data, size);
}

bool loader_trial;
static uint32_t began, reset_cause;
static bool offered;
static loader_menu_t menu;

void loader_menu_init(uint32_t cause)
{
    reset_cause = cause;
    offered = loader_trial = false;
}

/* Never open a second path around an unfinished setup, erase, install,
 * or a lock. Even a damaged nonempty lock record needs the real unlock. */
static bool preferences(loader_menu_t *m)
{
    static uint32_t scratch[S3_STORE_SCRATCH / 4];
    uint8_t home[S3_HOME_BYTES], display[S3_DISPLAY_BYTES];
    if (!s3_store_mount(scratch, sizeof scratch) ||
        s3_app_load(S3_SYSTEM_ID, S3_FRESH_KEY, NULL, 0) ||
        s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home) != sizeof home ||
        home[0] != 1 || home[1] != 1)
        return false;
    guest_note_t note = {0};
    size_t n = s3_app_load(S3_SYSTEM_ID, S3_GUEST_KEY, &note, sizeof note);
    if (n > sizeof note || note.name[sizeof note.name - 1] || (note.flags & (GUEST_NOTE_COPY | GUEST_NOTE_MOVE)))
        return false;
    m->files = note.flags & GUEST_NOTE_FILES;
    m->locked = s3_app_load(S3_SYSTEM_ID, S3_LOCK_KEY, NULL, 0) != 0;
    if (s3_app_load(S3_SYSTEM_ID, S3_DISPLAY_KEY, display, sizeof display) == sizeof display)
        memcpy(m->language, display, sizeof m->language);
    return true;
}

static bool installed(void)
{
    const ota_io_t io = {.read = read_at};
    guest_record_t r;
    return guest_look(&io, &r) == GUEST_HERE;
}

void loader_menu_hint(uint32_t slot)
{
    offered = false;
    if (loader_trial || S3_PANEL_HANDOFF > 100 || *S3_STOPS != s3_stops_word(0) || reset_cause == 5)
        return;
    menu = (loader_menu_t){0};
    if (s3_stop_cause(reset_cause)) {
        uint32_t word = GUEST_STORE, kind = word & 0xfffc0000u;
        menu.starting = word == guest_word_make(GUEST_ASKED, 0, 0);
        menu.returning = kind == guest_word_make(GUEST_RUNS, 0, 0);
        if (kind == guest_word_make(GUEST_BACK, 0, 0) ||
            (menu.returning && ((word >> 16) & 3) == GUEST_STARTS))
            return; /* Keep the crash report and the three-strike rule. */
    }
    if (!preferences(&menu))
        return;
    menu.guest = slot == OTA_A && installed();
    if ((menu.starting || menu.returning) && !menu.guest)
        return;
    if (!s3_keys_init() || !loader_draw(&menu, MENU_HINT))
        return;
    began = loader_menu_clock();
    offered = true;
}

uint32_t loader_menu_pick(void)
{
    if (!offered || S3_PANEL_HANDOFF > 100)
        return PICK_LATER;
    loader_screen_set(S3_BOOT_READY);
    if (S3_PANEL_HANDOFF > 100)
        return PICK_LATER;
    /* Esc can keep us here longer than a restarting guest's RTC timeout. */
    if (menu.returning)
        guest_watchdog_stop();
    uint32_t pick = loader_choose(&menu, began);
    if (pick == PICK_GUEST && (menu.locked || !menu.guest || !installed()))
        pick = PICK_HOME;
    /* Leave RTC ownership to the verified primary, even on cancellation. */
    if (pick != PICK_LATER && S3_PANEL_HANDOFF && S3_PANEL_HANDOFF < 100)
        loader_screen_set(100);
    return pick;
}
