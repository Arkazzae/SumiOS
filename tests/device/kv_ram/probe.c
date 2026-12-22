/* Real scheduler and snapshot format. The only backing device is tests/nor.c. */
#include "scheduler.h"
#include "clock.h"
#include "store.h"
#include "tests/nor.h"
#include <string.h>
#ifdef S3_COLD_BOOT
#include "boot/uart.h"
#include "boot/loader/trial.h"
#define send emit
#else
#include "usb.h"
#define send usb_send
#endif

static _Alignas(4) uint8_t scratch[S3_STORE_SCRATCH];
extern volatile unsigned stack_guard[];
static s3_task_t flush;
static unsigned calls;
static bool saved;

static uint32_t cycles(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

static void commit(void *unused, uint32_t now)
{
    (void)unused;
    (void)now;
    ++calls;
    saved = s3_store_flush();
}

static bool mount(void)
{
    return s3_store_mount(scratch, sizeof scratch) && s3_storage() == S3_FLASH && !nor.invalid;
}

/* A note of odd length puts fields of the variable tail on odd addresses.
 * Eight 1 KiB records force a new three-sector bank at every commit. */
static bool records(unsigned generation, bool write)
{
    uint8_t value[1024], check[1024];
    uint8_t note[] = {'k', 'v', (uint8_t)generation};
    if (write) {
        if (!s3_save(S3_NOTE, note, sizeof note))
            return false;
    } else if (s3_load(S3_NOTE, check, sizeof check) != sizeof note ||
               memcmp(note, check, sizeof note)) {
        return false;
    }
    for (unsigned i = 0; i < 8; ++i) {
        char key[] = {(char)('a' + i), 0};
        for (unsigned j = 0; j < sizeof value; ++j)
            value[j] = generation * 11 + i * 17 + j;
        if (write) {
            if (!s3_app_save("probe", key, value, sizeof value))
                return false;
        } else if (s3_app_load("probe", key, check, sizeof check) != sizeof check ||
                   memcmp(value, check, sizeof value)) {
            return false;
        }
    }
    return true;
}

/* An emulator on a busy computer can be held for longer than the wait, which
 * is then over before it begins. One of the waits still has to end with the
 * timer's interrupt there, and on the board each of them. */
#ifdef S3_COLD_BOOT
enum { WAKES = 1, LATE_MS = 10000 };
#else
enum { WAKES = 7, LATE_MS = 100 };
#endif
static unsigned wakes;

static bool snapshot(unsigned generation, unsigned cut)
{
    reset_io();
    nor.fail_change = cut;
    nor.partial = 1;
    if (!records(generation, true) || s3_storage() != S3_PENDING || nor.programs || nor.erases)
        return false;
    /* Dispatch once, across the millisecond counter wrap. */
    s3_clock_t clock = {.boundary = cycles(), .ms = UINT32_MAX - 1};
    flush.run = commit;
    if (!s3_arm(&flush, clock.ms, 3, 0))
        return false;
    s3_run(&flush, 1, NULL, clock.ms);
    if (calls != generation - 1 || s3_wait(&flush, 1, clock.ms) != 3)
        return false;
    wakes += s3_idle_until(clock.boundary + 3 * 40000);
    s3_clock_update(&clock, cycles(), 40000);
    if (s3_wait(&flush, 1, clock.ms) || clock.ms - (UINT32_MAX - 1) > LATE_MS)
        return false;
    s3_run(&flush, 1, NULL, clock.ms);
    if (calls != generation || flush.armed || saved != !cut || nor.invalid)
        return false;
    if (cut) {
        const uint8_t *header = disk + S3_SECTOR;
        if (s3_storage() != S3_FAILED || nor.erases != 3 || nor.programs + nor.erases != cut ||
            memcmp(header, "SKV2", 4) || header[4] != generation)
            return false;
        for (unsigned i = 8; i < 16; ++i)
            if (header[i] != 0xff)
                return false;
    }
    return mount() && records(cut ? generation - 1 : generation, false);
}

static bool exercise(void)
{
    memset(disk, 0xff, S3_VOLUME);
    if (!mount())
        return false;
    for (unsigned i = 1; i <= 5; ++i)
        if (!snapshot(i, 0) || nor.erases)
            return false;
    send("@kv-five-banks\n");
    /* Reuse the oldest bank, then cut halfway through the final header. */
    unsigned cut = 3 + nor.programs;
    if (!snapshot(6, cut))
        return false;
    send("@kv-recovered-5\n");
    if (!snapshot(7, 0) || nor.erases != 3)
        return false;
    send("@kv-reused-7\n");
    reset_io();
    nor.fail_read = S3_VOLUME / S3_SECTOR;
    if (mount() || nor.invalid || s3_storage() != S3_FAILED || s3_store_flush() ||
        s3_load(S3_NOTE, NULL, 0) || s3_app_load("probe", "a", NULL, 0) ||
        nor.programs || nor.erases)
        return false;
    reset_io();
    return mount() && records(7, false) && wakes >= WAKES;
}

void probe(void)
{
#ifdef S3_COLD_BOOT
    s3_confirm_boot();
#else
    if (s3_clock_mhz(*(volatile unsigned *)0x600c0060, *(volatile unsigned *)0x600c0010) != 40) {
        send("!clock\n");
        return;
    }
#endif
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
    send("@kv-ram\n");
    bool ok = exercise();
    for (unsigned i = 0; i < 16; ++i)
        ok &= stack_guard[i] == 0xace0face;
    send(ok ? "@kv-done\n" : "!data\n");
}
