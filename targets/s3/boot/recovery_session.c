/* QEMU only. Four starts on one disposable disk: a fault in an app, a
 * hang in an app, the factory reset from Settings, and what it left. The
 * vectors, the records in RTC memory, the restarts, the store and the shell
 * are the board's, and so is the way of the clock through all four. The
 * emulator does not run the guard's timer until the reserved bit 22 is
 * written (trial_test.c), so this file does that. */
#include "app.h"
#include "card/apps.h"
#include "civil.h"
#include "crash.h"
#include "desktop.h"
#include "guard.h"
#include "keys.h"
#include "preferences.h"
#include "rtc.h"
#include "store.h"
#include "boot/loader/trial.h"
#include "uart.h"
#include <string.h>

#define UTC INT64_C(1797973200000000)

/* RTC memory starts cleared in the emulator. */
#define BOOT_COUNT (*(volatile uint32_t *)0x50000040)
enum { FAULT, HANG, ERASE, FIRST };
static unsigned step;

bool s3_button(void) { return false; }

/* The store is mounted and nothing is drawn yet. */
bool s3_keys_init(void)
{
    if (BOOT_COUNT == ERASE)
        s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES);
    return true;
}

static bool record(unsigned kind, unsigned cause)
{
    s3_crash_t c;
    return s3_crash_last(&c) && c.kind == kind && c.cause == cause && c.pc >> 24 >= 0x40 &&
           c.pc >> 24 <= 0x43 && c.build && !strcmp(c.app, "qr") && c.app_version[0];
}

__attribute__((noinline)) static void hang(void)
{
    S3_TG0(0x64) = S3_WDT_KEY;
    S3_TG0(0x50) = 200;
    S3_TG0(0x54) = 60000;
    S3_TG0(0x48) |= 1u << 22;
    S3_TG0(0x60) = 1;
    S3_TG0(0x64) = 0;
    for (;;) {}
}

/* The clock set in the first start, seconds later. A restart keeps it. */
static bool kept(void)
{
    int64_t utc = s3_wall_utc();
    return utc > UTC + 100000 && utc < UTC + 120000000;
}

/* The keys from the first tile to QR and into it, then 0. */
static int open_qr(unsigned n)
{
    unsigned right = APPS - START + (unsigned)s3_apps_find("qr");
    return n < right ? S3_KEY_RIGHT : n == right ? S3_KEY_ENTER : 0;
}

/* Once the start is confirmed and the last key's work is on flash. */
int s3_key_typing(bool typing)
{
    (void)typing;
    if (!s3_guard_on() || s3_storage() == S3_PENDING || !S3_RTC->period) /* Measured after a second. */
        return 0;
    unsigned n = step++;
    switch (BOOT_COUNT) {
    case FAULT:
        if (!n) {
            s3_app_save("mail", "token", "secret", 6);
            s3_wall_set_us(UTC);
        }
        if (open_qr(n))
            return open_qr(n);
        if (strcmp(s3_app_id(), "qr"))
            break;
        ++BOOT_COUNT;
        emit("@recovery-fault\n");
        __asm__ volatile ("ill");
        break;
    case HANG:
        if (!n) {
            if (!record(S3_CRASH_FAULT, 0) || *s3_app_id() || !kept())
                break;
            emit("@recovery-record\n");
            return S3_KEY_ESC; /* The message. */
        }
        if (open_qr(n - 1))
            return open_qr(n - 1);
        if (strcmp(s3_app_id(), "qr"))
            break;
        ++BOOT_COUNT;
        emit("@recovery-hang\n");
        hang();
        break;
    case ERASE: {
        /* The reset is the last row of This device, where the list stops. There
         * are more steps down than rows, so that a new row changes nothing. */
        static const int keys[] = {
            S3_KEY_ENTER, 't', 'h', 'i', 's', S3_KEY_ENTER, S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN,
            S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN,
            S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_DOWN, S3_KEY_ENTER,
            S3_KEY_RIGHT, S3_KEY_ENTER, S3_KEY_ENTER,
        };
        if (!n && (!record(S3_CRASH_HANG, 0) || !kept() || s3_app_load("mail", "token", NULL, 0) != 6))
            break;
        if (n == sizeof keys / sizeof *keys - 1) {
            ++BOOT_COUNT;
            emit("@recovery-erase\n");
        }
        if (n < sizeof keys / sizeof *keys)
            return keys[n];
        break;
    }
    case FIRST: {
        s3_crash_t c;
        if (s3_crash_last(&c) || !kept() || s3_app_load("mail", "token", NULL, 0) ||
            s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, NULL, 0) ||
            s3_app_load(S3_SYSTEM_ID, S3_FRESH_KEY, NULL, 0) != 1 || s3_storage() != S3_FLASH)
            break;
        emit("@recovery-ok\n");
        for (;;) {}
    }
    }
    emit("!recovery\n");
    for (;;) {}
}
