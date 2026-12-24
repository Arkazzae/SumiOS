#pragma once
#include "clock.h"
#include <stdbool.h>
#include <stdint.h>

#ifndef S3_COLD_BOOT
/* A reset through USB Serial/JTAG can leave the ROM's RTC and super
 * watchdogs counting. Feed on actual progress and relock each register.
 * Preserve their enable state, reset action and deadlines. S3 TRM ch. 13. */
static inline void s3_ram_progress(void)
{
    volatile uint32_t *rtc = (volatile uint32_t *)0x60008000;
    rtc[0xb0 / 4] = 0x50d83aa1;
    rtc[0xac / 4] = 1u << 31;
    rtc[0xb0 / 4] = 0;
    uint32_t swd = rtc[0xb4 / 4];
    if (!(swd & (3u << 30))) { /* Manual feeding, enabled. */
        rtc[0xb8 / 4] = 0x8f1d312a;
        rtc[0xb4 / 4] = swd | (1u << 29);
        rtc[0xb8 / 4] = 0;
    }
}
#endif

#if S3_VENDOR_ON
/* False while the host has not read the last packet, or there is none. */
static inline bool usb_free(void)
{
    return *(volatile uint32_t *)0x60038004 & 2;
}
#endif

/* USB Serial/JTAG IN FIFO. Keep the final partial packet separate. */
static inline void usb_send(const char *s)
{
#ifndef S3_COLD_BOOT
    s3_ram_progress();
#endif
    volatile uint32_t *fifo = (volatile uint32_t *)0x60038000;
    volatile uint32_t *status = (volatile uint32_t *)0x60038004;
    while (*s) {
        uint32_t start;
        __asm__ volatile ("rsr.ccount %0" : "=a"(start));
        while (!(*status & 2)) {
            uint32_t now;
            __asm__ volatile ("rsr.ccount %0" : "=a"(now));
            if (now - start > 100000 * s3_ticks_us)
                return;
        }
        /* At most 63 bytes, so each explicit flush is a short packet. */
        for (unsigned i = 0; i < 63 && *s; ++i)
            *fifo = (unsigned char)*s++;
        *status = 1;
    }
}
