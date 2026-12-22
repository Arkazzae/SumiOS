/* QEMU only. Three starts of the packaged board as it is delivered, with the
 * home screen and no small launcher, on one disposable disk: the first setup
 * with keys, the home screen it leaves, and the home screen again after its
 * record was damaged. So this file has its own keys and does without input.c. */
#include "app.h"
#include "desktop.h"
#include "guard.h"
#include "home.h"
#include "keys.h"
#include "store.h"
#include "uart.h"
#include <string.h>

/* RTC memory starts cleared in the emulator. */
#define BOOT_COUNT (*(volatile uint32_t *)0x50000040)
enum { SETUP, HOME_AGAIN, DAMAGED };
static unsigned step;

bool s3_button(void) { return false; }
bool s3_keys_init(void) { return true; }
bool s3_keys_waiting(void) { return false; }

static bool record(void)
{
    uint8_t v[S3_HOME_BYTES];
    return s3_storage() == S3_FLASH && s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, v, sizeof v) == sizeof v &&
           !memcmp(v, (uint8_t[]){1, 1, 1, 0, 0, 0}, sizeof v);
}

/* The next key. 0 while the last one's work waits for the flash, and at the end. */
static int next(void)
{
    /* G0 in the setup and at its end, where the small launcher would open. */
    static const int first[] = {
        GO_HOME, S3_KEY_ENTER, S3_KEY_ENTER, 'l', 'o', 'n', 'd', 'o', 'n', S3_KEY_ENTER, S3_KEY_ENTER, GO_HOME,
    };
    static const int search[] = {GO_HOME, 'q', 'r', S3_KEY_ENTER};
    if (!s3_guard_on() || s3_storage() == S3_PENDING)
        return 0;
    unsigned n = step++, boot = BOOT_COUNT;
    if (boot == SETUP) {
        if (!n && (!s3_home_editing() || s3_home_settings()))
            goto wrong;
        if (n < sizeof first / sizeof *first)
            return first[n];
        n -= sizeof first / sizeof *first;
    } else if (!n && (!record() || s3_home_editing())) {
        goto wrong;
    }
    if (n < sizeof search / sizeof *search)
        return search[n];
    if (n == sizeof search / sizeof *search)
        return strcmp(s3_app_id(), "qr") ? '!' : GO_HOME;
    if (*s3_app_id() || !record())
        goto wrong;
    if (boot == HOME_AGAIN && n == sizeof search / sizeof *search + 1) {
        s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, "?", 1);
        if (!s3_store_flush())
            goto wrong;
    }
    emit(boot == SETUP ? "@start-setup\n" : boot == HOME_AGAIN ? "@start-home\n" : "@start-repaired\n");
    if (boot == DAMAGED)
        for (;;) {}
    ++BOOT_COUNT;
    s3_restart();
wrong:
    emit("!start\n");
    for (;;) {}
}

bool s3_key_event(keymap_t *map, int64_t now, os_key_t *out)
{
    (void)map;
    (void)now;
    int code = next();
    *out = (os_key_t){.code = (uint16_t)code, .kind = OS_PRESS};
    return code != 0;
}
