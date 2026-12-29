/* Fixed, byte-checked transcript. Storage and confirmations are synthetic.
 * No flash driver, card pins, package code or user files are accessible. */
#include "transfer.h"
#include "app.h"
#include "card/apps.h"
#include "scheduler.h"
#include "tests/files_disk.h"
#include "sumios/system.h"
#include "file_script.h"
#include <string.h>
#ifdef S3_COLD_BOOT
#include "boot/uart.h"
#include "boot/loader/trial.h"
#define report emit
#else
#include "usb.h"
#define report usb_send
#endif

static unsigned received, sent;
static bool mismatch;
extern volatile unsigned stack_guard[];

bool os_time(os_time_t *time)
{
    (void)time;
    return false;
}

/* No app packages here, only files. */
s3_apps_open_t s3_transfer_says(const char *id, uint32_t size, const uint8_t sha256[32])
{
    (void)id;
    (void)size;
    (void)sha256;
    return S3_APPS_FOREIGN;
}

uint8_t *s3_app_staging(unsigned size)
{
    (void)size;
    return NULL;
}

s3_apps_open_t s3_transfer_install(const char *id, const uint8_t *package, uint32_t size,
                                   const uint8_t *allow)
{
    (void)id;
    (void)package;
    (void)size;
    (void)allow;
    return S3_APPS_FOREIGN;
}

static unsigned incoming(uint8_t *bytes, unsigned room)
{
#ifdef S3_COLD_BOOT
    unsigned n = room < 31 ? room : 31;
    if (n > sizeof requests - received)
        n = sizeof requests - received;
    memcpy(bytes, requests + received, n);
#else
    unsigned n = s3_transfer_usb.receive(bytes, room);
#endif
    if (n > sizeof requests - received || memcmp(bytes, requests + received, n)) {
        mismatch = true;
        return 0;
    }
    received += n;
    return n;
}

static unsigned outgoing(const uint8_t *bytes, unsigned count)
{
    if (count > sizeof replies - sent || memcmp(bytes, replies + sent, count)) {
        mismatch = true;
        return 0;
    }
#ifdef S3_COLD_BOOT
    unsigned n = count < 17 ? count : 17;
#else
    unsigned n = s3_transfer_usb.send(bytes, count);
#endif
    sent += n;
    return n;
}

static uint32_t cycles(void)
{
    uint32_t tick;
    __asm__ volatile ("rsr.ccount %0" : "=a"(tick) :: "memory");
    return tick;
}

static bool session(unsigned attempt)
{
    static const s3_transfer_link_t link = {
        incoming, outgoing, s3_transfer_says, s3_app_staging, s3_transfer_install
    };
    const s3_transfer_view_t *view = s3_transfer();
    s3_clock_t clock = {.boundary = cycles()};
    s3_transfer_open(0);
    bool confirmed = false;
    for (;;) {
        uint32_t now = s3_clock_update(&clock, cycles(), 40000);
        if (now >= 5000)
            return false;
        int delay = s3_transfer_step(now, &link);
        if (mismatch)
            return false;
        if (delay < 0)
            break;
        if (view->state == LINK_CONFIRM) {
            if (strcmp(view->code, codes[attempt]) ||
                view->op != (attempt == 2 ? LINK_GET : LINK_PUT))
                return false;
            if (!attempt)
                s3_transfer_cancel();
            else
                confirmed = s3_transfer_allow(now);
        }
    }
    if (!attempt)
        return view->state == LINK_ERROR && !model.started && !model.writes && !model.reads;
    return confirmed && view->state == LINK_DONE && view->percent == 100 && !model.fault;
}

void probe(void)
{
#ifdef S3_COLD_BOOT
    s3_confirm_boot();
#else
    if (s3_clock_mhz(*(volatile unsigned *)0x600c0060, *(volatile unsigned *)0x600c0010) != 40) {
        report("!clock\n");
        return;
    }
#endif
    for (unsigned i = 0; i < 16; ++i)
        stack_guard[i] = 0xace0face;
    files_fixture(true);
    report("@file-ram\n");
    bool ok = session(0) && session(1) && model.writes && session(2);
    s3_transfer_close();
    for (unsigned i = 0; i < 16; ++i)
        ok &= stack_guard[i] == 0xace0face;
    ok &= received == sizeof requests && sent == sizeof replies;
    report(ok ? "@file-done\n" : "!data\n");
}
