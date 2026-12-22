#pragma once

#include "crash.h"

/* The loader's watchdog, MWDT0, after the system has confirmed its start.
 * The scheduler feeds it once a pass, when every task that was due has
 * returned, so an app or a service that never returns lets it run out.
 *
 * The limit has to cover the longest step without a sign of progress. On
 * the 40 MHz clock of a cold boot that is a TLS client's RSA-3072
 * signature, about 4 s by the count of its multiplications. Slower work
 * reports each part it finishes: a sector of the card, a page of the
 * library. Those reports stop counting after two minutes in one pass, or
 * an app that reads a file for ever would never be stopped. */
enum { S3_GUARD_LIMIT = 15000, S3_GUARD_WORK = 120000, S3_GUARD_GRACE = 500 }; /* ms */

/* A pass has ended at this CCOUNT and scheduler time. */
static inline void s3_guard_passed(s3_run_t *run, uint32_t cycles, uint32_t ms)
{
    run->boundary = cycles;
    run->spent = 0;
    run->ms = ms;
}

/* Part of a long step is done. Whether that still earns more time. Call
 * at least once per CCOUNT revolution, 17 s at 240 MHz. */
static inline bool s3_guard_earned(s3_run_t *run, uint32_t cycles, uint32_t per_ms)
{
    uint32_t elapsed = (cycles - run->boundary) / per_ms;
    run->boundary += elapsed * per_ms;
    run->spent += elapsed;
    return run->spent < S3_GUARD_WORK;
}

/* The main stack: 12 KiB above the 64 bytes at stack_guard (ram.ld). The
 * words below the first frame are filled with a pattern, and the lowest one
 * that changed shows how deep the stack has been. The fill stops the margin
 * short of the frame that runs it, so no result is lower than that frame's
 * depth and the margin. Fibers have stacks of their own. */
enum { S3_STACK_BYTES = 12 * 1024, S3_STACK_MARGIN = 128, S3_STACK_PATTERN = 0x57ac57ac };
enum { S3_STACK_FIRST, S3_STACK_END }; /* After the first picture, end of a session. */

/* Inlined: a call would have a frame inside the words that are filled. */
static inline __attribute__((always_inline)) void s3_stack_fill(volatile uint32_t *low,
                                                                volatile uint32_t *end)
{
    while (low < end)
        *low++ = S3_STACK_PATTERN;
}

/* Bytes from the lowest changed word to the top. */
static inline unsigned s3_stack_depth(const volatile uint32_t *low, const volatile uint32_t *top)
{
    while (low < top && *low == S3_STACK_PATTERN)
        ++low;
    return (unsigned)(top - low) * sizeof *low;
}

#ifdef S3_GUARD
void s3_guard_boot(void);         /* Vectors and the record of the last run. */
void s3_guard_start(void);        /* Once the start is confirmed. */
bool s3_guard_on(void);
void s3_guard_pass(uint32_t now); /* From the scheduler's loop only. */
void s3_guard_working(void);
void s3_guard_watch(void);        /* Once stack_guard is filled. */
unsigned s3_stack_used(void);     /* Deepest use in bytes, the guard not counted. */
void s3_stack_report(unsigned when); /* One "K" line, from runtime.c. */
/* A restart that the system wants. The loader does not count it as a stop. */
__attribute__((noreturn)) void s3_restart(void);
/* The system cannot go on. Leaves a record and restarts. */
__attribute__((noreturn)) void s3_fault_stop(unsigned why);
#ifndef __XTENSA__
/* The host test's clock and watchdog. */
uint32_t s3_guard_cycles(void);
uint32_t s3_guard_per_ms(void);
void s3_watchdog_progress(void);
#endif
#endif
