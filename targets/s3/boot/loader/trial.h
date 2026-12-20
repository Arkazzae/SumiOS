#pragma once

#include "image.h"

/* The first 40 bytes of RTC slow RAM belong to the cold boot loader.
 * A digital reset preserves these words. Never trust them on power-up. */
typedef struct {
    uint32_t pending, digest[8], slot;
} s3_trial_t;

enum { S3_PENDING_BOOT = 0x53554d49 };

static inline bool s3_unconfirmed(const volatile s3_trial_t *record, uint32_t cause,
                                  const image_t *image)
{
    switch (cause) {
    case 3: case 12: /* Software reset of the digital core or CPU0. */
    case 7: case 8: case 9: case 11: case 13: case 17: /* Watchdogs. */
        break;
    default:
        return false;
    }
    if (record->pending != S3_PENDING_BOOT)
        return false;
    for (unsigned i = 0; i < 8; ++i)
        if (record->digest[i] != image->digest[i])
            return false;
    return true;
}

static inline void s3_mark_trial(volatile s3_trial_t *record, const image_t *image)
{
    record->pending = 0;
    for (unsigned i = 0; i < 8; ++i)
        record->digest[i] = image->digest[i];
    record->pending = S3_PENDING_BOOT;
}

#ifdef __XTENSA__
#define S3_TRIAL ((volatile s3_trial_t *)0x50000000)
#define S3_TG0(offset) (*(volatile uint32_t *)(0x6001f000 + (offset)))
enum {
    S3_WDT_KEY = 0x50d83aa1,
    S3_WDT_DIV = 40000,
    S3_WDT_TICKS = 16000,
};

static inline void s3_watchdog_progress(void)
{
    S3_TG0(0x64) = S3_WDT_KEY;
    S3_TG0(0x60) = 1;
    S3_TG0(0x64) = 0;
}

static inline void s3_begin_boot(const image_t *image, unsigned slot)
{
    S3_TRIAL->slot = slot;
    s3_mark_trial(S3_TRIAL, image);
    /* MWDT0 stage 0 resets the digital core after 8 s at 80 MHz APB,
     * 16 s at 40 MHz. No interrupt handler or CPU scheduling required. */
    S3_TG0(0x64) = S3_WDT_KEY;
    S3_TG0(0x48) = 0;
    S3_TG0(0x4c) = (uint32_t)S3_WDT_DIV << 16;
    S3_TG0(0x50) = S3_WDT_TICKS;
    S3_TG0(0x48) = (1u << 31) | (3u << 29) | (7u << 15) | (7u << 18);
    S3_TG0(0x60) = 1;
    S3_TG0(0x64) = 0;
}

static inline void s3_confirm_boot(void)
{
    S3_TRIAL->pending = 0;
    S3_TG0(0x64) = S3_WDT_KEY;
    S3_TG0(0x48) = 0;
    S3_TG0(0x64) = 0;
}
#endif
