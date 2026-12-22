/* QEMU only. Three starts of the clock's record in RTC memory, on the
 * emulator's own RTC timer: it is measured, the clock is set, and a reset of
 * the core as the system's own restart takes both along. */
#include "civil.h"
#include "clock.h"
#include "loader/trial.h"
#include "rtc.h"
#include "uart.h"

#define UTC INT64_C(1797973200000000)
unsigned s3_ticks_us;
static bool known;
static int64_t base, tick;
void s3_wall_update(int64_t now) { tick = now; }
int64_t s3_wall_utc(void) { return known ? base + tick : INT64_MIN; }
void s3_wall_set_us(int64_t utc) { base = utc - tick; known = true; }

static uint32_t cycles(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

static void tell(char tag, uint32_t value)
{
    char line[11] = {tag, [9] = '\n'};
    for (unsigned i = 0; i < 8; ++i)
        line[1 + i] = "0123456789abcdef"[value >> (28 - i * 4) & 15];
    emit(line);
}

static void run(unsigned ms)
{
    static int64_t now;
    static uint32_t last;
    if (!last)
        last = cycles();
    while (ms--) {
        while (cycles() - last < s3_ticks_us * 1000) {}
        last += s3_ticks_us * 1000;
        s3_rtc_keep(now += 1000);
    }
}

void probe(void)
{
    s3_ticks_us = s3_clock_start();
    s3_confirm_boot();
    s3_rtc_restore(0);
    int64_t utc = s3_wall_utc();
    tell('c', s3_rtc_cause());
    tell('p', S3_RTC->period);
    if (!known) {
        emit("@rtc-unset\n");
        run(1500);
        tell('p', S3_RTC->period);
        s3_wall_set_us(UTC);
        run(500);
    } else if (utc < UTC + 500000 || utc > UTC + 5000000) {
        emit("!rtc\n");
        for (;;) {}
    } else {
        tell('m', (uint32_t)((utc - UTC) / 1000));
        emit("@rtc-kept\n");
        if (utc > UTC + 1500000)
            for (;;) {}
        run(1000);
    }
    *S3_STOPS = s3_stops_word(S3_WANTED);
    *(volatile uint32_t *)0x60008000 |= 1u << 31;
    for (;;) {}
}
