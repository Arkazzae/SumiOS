/* The wall clock over restarts, on a model of the RTC timer: a counter that
 * outlives resets, runs at a rate of its own and is latched a slow clock's
 * period after it was asked. Real time is `at`, in ns. */
#include "test.h"
#include "../civil.h"
#include "../rtc.h"
#include <stddef.h>
#include <string.h>

#define UTC INT64_C(1797973200000000) /* 2026-12-22 */
#define SECOND INT64_C(1000000)

static uint64_t at, count_at, latched, taken;
static double hz = 136000;
static uint64_t begin; /* The counter at `at` 0. */
static unsigned cause;
static bool pending, stopped;
static uint32_t update = 7u << 27; /* The other triggers, which stay. */

static uint64_t counter(uint64_t when)
{
    return (begin + (uint64_t)((double)when * hz / 1e9)) & ((UINT64_C(1) << 48) - 1);
}

uint32_t s3_rtc_rd(uint32_t address)
{
    if (pending && at - taken >= (uint64_t)(2e9 / hz)) {
        latched = stopped ? count_at : counter(taken);
        pending = false;
    }
    switch (address) {
    case 0x6000800c: return update;
    case 0x60008010: return (uint32_t)latched;
    case 0x60008014: return (uint32_t)(latched >> 32) | 0xabcd0000; /* Reserved bits. */
    case 0x60008038: return cause | 14u << 6; /* And CPU 1's. */
    }
    CHECK(false);
    return 0;
}

void s3_rtc_wr(uint32_t address, uint32_t value)
{
    CHECK_EQ(address, 0x6000800c);
    CHECK_EQ(value, update | 1u << 31);
    pending = true;
    taken = at;
}

void s3_rtc_wait(unsigned us)
{
    at += us * UINT64_C(1000);
}

/* civil.c's, without the city. */
static bool known;
static int64_t base, tick;
void s3_wall_update(int64_t now) { tick = now; }
int64_t s3_wall_utc(void) { return known ? base + tick : INT64_MIN; }
void s3_wall_set_us(int64_t utc) { base = utc - tick; known = true; }

/* The system: its clock in whole ms from the start of the loop. */
static uint64_t started, truth;
static int64_t now_us(void) { return (int64_t)((at - started) / 1000000 * 1000); }

static void run(int64_t us)
{
    for (uint64_t end = at + (uint64_t)us * 1000; at < end; at += 4000000)
        s3_rtc_keep(now_us());
}

static void set(int64_t utc)
{
    s3_wall_update(now_us());
    s3_wall_set_us(utc);
    truth = at;
}

/* `boot` us from the reset to the loop, with a first picture before. */
static void restart(unsigned why, int64_t off)
{
    cause = why;
    known = false;
    base = tick = 0;
    at += (uint64_t)off * 1000;
    s3_rtc_restore(0);
    at += 700 * UINT64_C(1000000);
    started = at;
    s3_rtc_restore(0);
}

static void power(void)
{
    memset(S3_RTC, 0x5a, sizeof *S3_RTC);
    at = 0;
    pending = stopped = false;
    begin = 0;
    restart(1, 1000000);
    CHECK(!known);
}

/* us that the clock is wrong. */
static int64_t off_by(int64_t utc)
{
    s3_wall_update(now_us());
    int64_t e = s3_wall_utc() - (utc + (int64_t)((at - truth) / 1000));
    return e < 0 ? -e : e;
}

static void rates(void)
{
    static const double all[] = {136000, 122400, 149600, 90000, 200000};
    for (unsigned i = 0; i < sizeof all / sizeof *all; ++i) {
        hz = all[i];
        power();
        run(40 * SECOND);
        set(UTC);
        run(3333333);
        CHECK(off_by(UTC) < 3000);
        static const unsigned causes[] = {3, 5, 7, 8, 9, 11, 12, 13, 17, 20, 21, 22};
        for (unsigned c = 0; c < sizeof causes / sizeof *causes; ++c) {
            restart(causes[c], 2 * SECOND);
            CHECK(known);
            CHECK(off_by(UTC) < 3000 * (int64_t)(c + 1));
            run(17 * SECOND + 123456);
        }
        CHECK(off_by(UTC) < 40000);
        /* The measured period, within a thousandth. */
        double period = S3_RTC->period / 1048576.0 * hz / 1e6;
        CHECK(period > 0.999 && period < 1.001);
    }
    hz = 136000;
}

/* A clock set in the first moments, and a restart before the next record. */
static void soon(void)
{
    power();
    run(1100000);
    set(UTC);
    run(8000);
    restart(3, SECOND);
    CHECK(known && off_by(UTC) < 10000);
    /* Before the rate is known the time is not guessed. */
    power();
    set(UTC);
    run(500000);
    restart(3, SECOND);
    CHECK(!known);
    /* Set again by a little: taken at once. */
    run(12 * SECOND);
    set(UTC);
    run(8000);
    set(UTC + 1500000);
    run(8000);
    restart(3, SECOND);
    CHECK(known && off_by(UTC + 1500000) < 10000);
    /* Not set: the rate stays, the time is still unknown. */
    power();
    run(12 * SECOND);
    restart(3, SECOND);
    CHECK(!known && S3_RTC->period);
}

static void lost(void)
{
    static const unsigned causes[] = {0, 1, 15, 16, 18, 19, 23, 63};
    for (unsigned i = 0; i < sizeof causes / sizeof *causes; ++i) {
        power();
        run(12 * SECOND);
        set(UTC);
        run(8000);
        restart(causes[i], SECOND);
        CHECK(!known && !S3_RTC->magic);
        run(12 * SECOND);
        CHECK(!known && S3_RTC->magic);
    }
}

static void broken(void)
{
    power();
    run(12 * SECOND);
    set(UTC);
    run(8000);
    s3_rtc_t good = *S3_RTC;
    for (unsigned bit = 0; bit < (offsetof(s3_rtc_t, check) + 4) * 8; ++bit) {
        *S3_RTC = good;
        ((uint8_t *)S3_RTC)[bit / 8] ^= (uint8_t)(1u << bit % 8);
        restart(3, 1000);
        CHECK(!known);
    }
    /* Another layout, with a sum of its own that is right: FNV-1a. */
    good.magic = 0x32435452;
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < offsetof(s3_rtc_t, check); ++i)
        h = (h ^ ((uint8_t *)&good)[i]) * 16777619u;
    good.check = h;
    *S3_RTC = good;
    restart(3, 1000);
    CHECK(!known && !S3_RTC->magic);
}

static void wrap(void)
{
    power();
    begin = (UINT64_C(1) << 48) - 136000 * 20;
    run(12 * SECOND); /* The measured stretch may lie over it, */
    set(UTC);
    run(5 * SECOND);
    restart(3, 3 * SECOND); /* and so may the restart. */
    CHECK(known && off_by(UTC) < 10000);
    CHECK(S3_RTC->count < 136000 * 60);
    run(30 * SECOND);
    CHECK(off_by(UTC) < 10000);
}

static void long_off(void)
{
    power();
    run(12 * SECOND);
    set(UTC);
    run(8000);
    restart(21, 3500 * SECOND);
    CHECK(known && off_by(UTC) < 3500000); /* A thousandth. */
    run(12 * SECOND);
    restart(21, 3700 * SECOND);
    CHECK(!known && S3_RTC->period);
    /* The timer began again from 0 although the cause says otherwise. */
    set(UTC);
    run(12 * SECOND);
    stopped = true;
    count_at = 5;
    restart(3, SECOND);
    CHECK(!known);
}

/* A timer that stands still, and one the system missed a stretch of. */
static void held(void)
{
    power();
    stopped = true;
    count_at = 77;
    set(UTC);
    run(30 * SECOND);
    CHECK_EQ(S3_RTC->period, 0);
    power();
    run(12 * SECOND);
    uint32_t period = S3_RTC->period;
    at += UINT64_C(17900) * 1000000;
    started += UINT64_C(17900) * 1000000;
    run(12 * SECOND);
    CHECK_EQ(S3_RTC->period / 100000, period / 100000);
}

int main(void)
{
    rates();
    soon();
    lost();
    broken();
    wrap();
    long_off();
    held();
    TEST_END();
}
