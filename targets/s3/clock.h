#pragma once

/* The CPU clock that SYSCLK_CONF and CPU_PER_CONF describe, 0 for one the
 * system does not run at. A boot from flash enters with such a one, the
 * crystal divided by 2: see s3_clock_start and clock.md. */
static inline unsigned s3_clock_mhz(unsigned sys, unsigned cpu)
{
    if (!(sys & 0xfff))
        return 40;
    if ((sys & 0xc00) != 0x400)
        return 0;
    switch (cpu & 3) {
    case 0: return 80;
    case 1: return 160;
    case 2: return (cpu & 4) ? 240 : 0;
    default: return 0;
    }
}

#if defined(S3_COLD_BOOT) || defined(S3_CLOCK_SWITCH)
extern unsigned s3_ticks_us;

/* What the chip's eFuse record asks for, and the switch with it, from RAM. */
unsigned s3_clock_codes(void);
unsigned s3_clock_switch(unsigned codes);

/* Take the CPU from whatever the ROM left to its full speed, or to the
 * 40 MHz crystal when that fails and in the rescue. Returns the MHz it then
 * runs at, for s3_ticks_us. Call it before anything counts cycles. */
static inline unsigned s3_clock_start(void)
{
#ifdef S3_RECOVERY
    return s3_clock_switch(0);
#else
    return s3_clock_switch(s3_clock_codes());
#endif
}
#else
/* An image loaded over USB keeps the 40 MHz of the ROM's download mode. */
enum { s3_ticks_us = 40 };

static inline unsigned s3_clock_start(void)
{
    return s3_clock_mhz(*(volatile unsigned *)0x600c0060, *(volatile unsigned *)0x600c0010);
}
#endif

/* One CCOMPARE1 alarm. Return one on an interrupt, zero for an expired deadline. */
unsigned s3_idle_until(unsigned deadline);
