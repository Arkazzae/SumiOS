#pragma once

#include "image.h"

/* The first 48 bytes of RTC slow RAM belong to the cold boot loader
 * (including the panel hint in screen.h).
 * A digital reset preserves these words. Never trust them on power-up. */
typedef struct {
    uint32_t pending, digest[8], slot;
} s3_trial_t;

enum { S3_PENDING_BOOT = 0x53554d49 };

/* What a hang, a fault or a missed deadline leaves. Power, the reset
 * button and the USB host's reset have causes of their own. */
static inline bool s3_stop_cause(uint32_t cause)
{
    switch (cause) {
    case 3: case 12: /* Software reset of the digital core or CPU0. */
    case 7: case 8: case 9: case 11: case 13: case 17: /* Watchdogs. */
        return true;
    default:
        return false;
    }
}

/* How often in a row the system stopped, in one word that checks itself.
 * The loader counts, so that a stop before the system's first line counts
 * too. The system starts again from 0 once it has run for a minute, and
 * leaves S3_WANTED before a restart of its own, which has the cause of a
 * fault. At the third stop the loader opens the rescue. The count stays
 * at S3_STOPS_MOST for the rescue to read and means 0 to the next start. */
enum { S3_STOPS_MOST = 3, S3_WANTED = 255, S3_STOPS_AGE = 60000 /* ms */ };

static inline uint32_t s3_stops_word(unsigned stops)
{
    return 0x53500000u | stops << 8 | (stops ^ 255);
}

static inline bool s3_stopped_often(volatile uint32_t *word, uint32_t cause)
{
    uint32_t last = *word;
    unsigned stops = last >> 8 & 255;
    if (last != s3_stops_word(stops) || (stops >= S3_STOPS_MOST && stops != S3_WANTED))
        stops = 0;
    stops = !s3_stop_cause(cause) || stops == S3_WANTED ? 0 : stops + 1;
    *word = s3_stops_word(stops);
    return stops == S3_STOPS_MOST;
}

static inline bool s3_unconfirmed(const volatile s3_trial_t *record, uint32_t cause,
                                  const image_t *image)
{
    if (!s3_stop_cause(cause))
        return false;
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
#define S3_STOPS ((volatile uint32_t *)0x50000028)
#define S3_TG0(offset) (*(volatile uint32_t *)(0x6001f000 + (offset)))
#else
extern volatile uint32_t s3_stops;
#define S3_STOPS (&s3_stops)
#endif

/* A host test brings its own registers. */
#ifdef S3_TG0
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
