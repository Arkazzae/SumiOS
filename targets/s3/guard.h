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

#ifdef S3_GUARD
void s3_guard_boot(void);         /* Vectors and the record of the last run. */
void s3_guard_start(void);        /* Once the start is confirmed. */
bool s3_guard_on(void);
void s3_guard_pass(uint32_t now); /* From the scheduler's loop only. */
void s3_guard_working(void);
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
