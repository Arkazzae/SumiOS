#pragma once

/* Preserve the ROM's clock setup. SYSCLK_CONF selects XTAL or PLL,
 * CPU_PER_CONF selects the CPU frequency when running from the PLL. */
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

#ifdef S3_COLD_BOOT
extern unsigned s3_ticks_us;
#else
enum { s3_ticks_us = 40 };
#endif

/* One CCOMPARE1 alarm. Return one on an interrupt, zero for an expired deadline. */
unsigned s3_idle_until(unsigned deadline);
