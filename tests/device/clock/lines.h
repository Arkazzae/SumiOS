/* What both probes print with, and the clock they trust. */
#pragma once
#include <stdint.h>
#ifdef S3_COLD_BOOT
/* In the emulator, for the program flow and the lines only. */
#include "boot/uart.h"
#include "boot/loader/trial.h"
#define usb_send emit
static void s3_ram_progress(void) {}
#else
#include "usb.h"
#endif

/* 16 MHz from the crystal, whatever the CPU does. */
enum { SYSTIMER = 0x60023000u };

static char text[384];
static unsigned used, lines;

static void add(const char *s)
{
    while (*s && used < sizeof text - 2)
        text[used++] = *s++;
}

static void hex(uint32_t v, int digits)
{
    char out[9];
    for (int i = 0; i < digits; ++i)
        out[i] = "0123456789abcdef"[(v >> (4 * (digits - 1 - i))) & 15];
    out[digits] = 0;
    add(out);
}

static void begin(const char *tag, const char *at)
{
    used = 0;
    add("#");
    hex(lines++, 2);
    add(" ");
    add(tag);
    if (at) {
        add(" at=");
        add(at);
    }
}

static void num(const char *key, uint32_t value)
{
    add(" ");
    add(key);
    add("=");
    hex(value, 8);
}

static void end(void)
{
    text[used++] = '\n';
    text[used] = 0;
    usb_send(text);
}

static uint32_t crystal_ticks(void)
{
    wr(SYSTIMER + 4, 1u << 30);
    for (unsigned i = 0; i < 1000 && !(rd(SYSTIMER + 4) & 1u << 29); ++i) {}
    return rd(SYSTIMER + 0x44);
}
