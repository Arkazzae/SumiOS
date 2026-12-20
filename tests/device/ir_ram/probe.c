/* Exercise RMT timing without routing the peripheral to any GPIO. */
#ifndef S3_IR_UNROUTED
#error "RMT output must stay internal"
#endif
#include "app.h"
#include "format.h"
#include "ir.h"
#include "sumios/devices.h"
#include "usb.h"

const char *s3_app_id(void) { return "remote"; }

static unsigned cycles(void)
{
    unsigned v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

static bool frame(bool samsung, unsigned expected)
{
    unsigned start = cycles();
    if (!os_ir(7, 0x85, samsung))
        return false;
    enum s3_ir_state status;
    do {
        status = s3_ir_poll();
    } while (status == IR_BUSY);
    unsigned us = (cycles() - start) / 40;
    char line[52];
    s3_snprintf(line, sizeof line, "rmt %u %u %u\n", (unsigned)samsung, status, us);
    usb_send(line);
    return status == IR_SENT && us >= expected - 100 && us <= expected + 100;
}

void probe(void)
{
    usb_send("@ir-ram\n");
    if (s3_clock_mhz(*(volatile unsigned *)0x600c0060, *(volatile unsigned *)0x600c0010) != 40) {
        usb_send("!clock\n");
        return;
    }
    const volatile unsigned *out = (const volatile unsigned *)0x60004554;
    for (unsigned pin = 0; pin <= 48; ++pin)
        if ((out[pin] & 511) == 81) {
            usb_send("!data\n");
            return;
        }
    usb_send(frame(false, 67980) && frame(true, 61220) ? "@ir-done\n" : "!data\n");
}
