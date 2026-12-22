#include "rtc.h"
#include "civil.h"
#include <stddef.h>
#include <string.h>

/* ESP32-S3 TRM v1.8: registers 10.4 to 10.6, table 10.3-2. Setting bit 31 of
 * UPDATE takes the count into LOW and HIGH. The other bits stay. */
enum {
    UPDATE = 0x6000800c, TAKE = 1u << 31,
    LOW = 0x60008010,
    HIGH = 0x60008014,           /* 15:0 */
    RESET_STATE = 0x60008038,    /* 5:0 the reason of CPU 0 */
    SETTLE = 30,                 /* us, four periods of the slow clock. */
};
#define COUNT_MASK ((UINT64_C(1) << 48) - 1)

#ifdef __XTENSA__
#include "clock.h"

static inline uint32_t s3_rtc_rd(uint32_t at)
{
    return *(volatile uint32_t *)at;
}

static inline void s3_rtc_wr(uint32_t at, uint32_t value)
{
    *(volatile uint32_t *)at = value;
}

static void s3_rtc_wait(unsigned us)
{
    uint32_t start, now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(start) :: "memory");
    do
        __asm__ volatile ("rsr.ccount %0" : "=a"(now) :: "memory");
    while (now - start < us * s3_ticks_us);
}
#else
s3_rtc_t s3_rtc;
#endif

static uint64_t count(void)
{
    s3_rtc_wr(UPDATE, s3_rtc_rd(UPDATE) | TAKE);
    /* The manual does not say how long it takes. An old count would be read
     * as a time in the past. */
    s3_rtc_wait(SETTLE);
    return (uint64_t)(s3_rtc_rd(HIGH) & 0xffff) << 32 | s3_rtc_rd(LOW);
}

static uint32_t sum(const s3_rtc_t *r)
{
    const uint8_t *p = (const uint8_t *)r;
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < offsetof(s3_rtc_t, check); ++i)
        h = (h ^ p[i]) * 16777619u;
    return h;
}

static bool usable(uint32_t period)
{
    return period >= S3_RTC_FAST && period <= S3_RTC_SLOW;
}

static void put(uint32_t period, uint64_t ticks, int64_t now, int64_t utc)
{
    s3_rtc_t r = {.magic = S3_RTC_MAGIC, .period = period, .count = ticks, .run = now, .utc = utc};
    r.check = sum(&r);
    *S3_RTC = r;
}

unsigned s3_rtc_cause(void)
{
    return s3_rtc_rd(RESET_STATE) & 63;
}

/* The resets of the core and of the CPU. The others reset the RTC too. */
static bool outlives(unsigned cause)
{
    switch (cause) {
    case 3: case 5: case 7: case 8: case 9: case 20: case 21: case 22: /* Core. */
    case 11: case 12: case 13: case 17: /* CPU. */
        return true;
    default:
        return false;
    }
}

void s3_rtc_restore(int64_t now)
{
    const s3_rtc_t r = *S3_RTC;
    if (!outlives(s3_rtc_cause()) || r.magic != S3_RTC_MAGIC || r.check != sum(&r) ||
        (r.period && !usable(r.period))) {
        memset(S3_RTC, 0, sizeof *S3_RTC);
        return;
    }
    uint64_t ticks = count(), gone = (ticks - r.count) & COUNT_MASK;
    int64_t utc = INT64_MIN;
    if (r.utc != INT64_MIN && r.period && gone <= ((uint64_t)S3_RTC_LONGEST << 20) / r.period) {
        utc = r.utc + (int64_t)(gone * r.period >> 20);
        s3_wall_update(now);
        s3_wall_set_us(utc);
    }
    put(r.period, ticks, now, utc);
}

void s3_rtc_keep(int64_t now)
{
    const s3_rtc_t *r = S3_RTC;
    s3_wall_update(now);
    int64_t utc = s3_wall_utc(), passed = now - r->run;
    bool ours = r->magic == S3_RTC_MAGIC;
    if (ours && passed < (r->period ? S3_RTC_STEP : S3_RTC_FIRST) &&
        (utc == INT64_MIN ? r->utc == utc : r->utc != INT64_MIN && utc - now == r->utc - r->run))
        return;
    uint64_t ticks = count(), gone = (ticks - r->count) & COUNT_MASK;
    uint32_t period = ours ? r->period : 0;
    if (ours && passed >= S3_RTC_FIRST && gone && passed < S3_RTC_LONGEST) {
        uint64_t measured = ((uint64_t)passed << 20) / gone;
        /* A stretch in which either clock was held says nothing. */
        if (measured >= S3_RTC_FAST && measured <= S3_RTC_SLOW)
            period = (uint32_t)measured;
    }
    put(period, ticks, now, utc);
}
