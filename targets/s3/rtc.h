#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The wall clock over a restart. The RTC timer counts the chip's slow clock
 * and goes on through every reset but a power-up (TRM v1.8, 10.3.3), and so
 * does RTC slow memory through the resets of the core and the CPU (7.1.3).
 * So the time is kept there with the timer's count at that moment.
 *
 * The slow clock is an RC oscillator of about 136 kHz (7.2.3) that differs
 * by per cents from chip to chip, so its rate is measured against the
 * system's clock, which runs from the crystal, and kept as well. */
enum {
    S3_RTC_MAGIC = 0x31435452,       /* RTC1, one for each layout. */
    S3_RTC_STEP = 10000000,          /* us between two records, and the measured stretch. */
    S3_RTC_FIRST = 1000000,          /* us of the first measurement, and the shortest. */
    S3_RTC_FAST = (1 << 20) * 3,     /* A tick at 333 kHz, in us / 2^20. */
    S3_RTC_SLOW = (1 << 20) * 15,    /* The same at 67 kHz. */
};
/* A longer stop leaves the clock unset: the oscillator drifts with the
 * temperature, and seconds would grow to minutes. */
#define S3_RTC_LONGEST INT64_C(3600000000)

typedef struct {
    uint32_t magic;
    uint32_t period; /* Of a tick in us / 2^20, 0 before the first measurement. */
    uint64_t count;  /* The timer, 48 bits. */
    int64_t run;     /* The system's clock at that count, us since the start. */
    int64_t utc;     /* us, INT64_MIN while the clock is not set. */
    uint32_t check, zero;
} s3_rtc_t;
_Static_assert(sizeof(s3_rtc_t) == 40, "RTC memory map in README.md");
#ifdef __XTENSA__
/* After the crash and the run (crash.h). */
#define S3_RTC ((s3_rtc_t *)0x500001c0)
#else
extern s3_rtc_t s3_rtc;
#define S3_RTC (&s3_rtc)
/* The timer of the test. */
uint32_t s3_rtc_rd(uint32_t at);
void s3_rtc_wr(uint32_t at, uint32_t value);
void s3_rtc_wait(unsigned us);
#endif

/* Why the CPU started, TRM table 7.1-1. */
unsigned s3_rtc_cause(void);
/* Sets the clock from the record, if both outlived the reset. The record then
 * starts from `now`, so it may be called again once the system's clock runs. */
void s3_rtc_restore(int64_t now);
/* From the scheduler's loop, right after it has read the clock. Renews the
 * record every ten seconds, and at once when the clock was set. */
void s3_rtc_keep(int64_t now);
