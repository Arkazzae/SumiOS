/* The CPU clock at system start. Facts, sources and the reasons for this
 * order are in clock.md.
 *
 * s3_clock_switch() and all it calls stay in RAM and name no address in
 * flash; ramcheck.py holds the product to that. So it has its own access
 * to the analog bus: radio/phy/analog.c reads a table and calls through
 * pointers. start.S has masked the interrupts. */
#include "clock.h"
#include <stdbool.h>
#include <stdint.h>

#if defined(S3_COLD_BOOT) || defined(S3_CLOCK_SWITCH)

#ifndef S3_CLOCK_MODEL
static inline uint32_t rd(uint32_t address)
{
    return *(volatile uint32_t *)(uintptr_t)address;
}

static inline void wr(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}

/* Only used while the CPU runs from the crystal, at 40 MHz or less. */
static void wait_us(unsigned us)
{
    unsigned start, now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(start) :: "memory");
    do
        __asm__ volatile ("rsr.ccount %0" : "=a"(now) :: "memory");
    while (now - start < us * 40);
}
#endif

enum {
    SYSCLK = 0x600C0060u,
    DIVIDER = 0x3ffu,           /* less one, for the crystal and the RC clock */
    SOURCE = 3u << 10,
    FROM_PLL = 1u << 10,
    CPU_PERIOD = 0x600C0010u,
    PERIOD = 3u,
    PLL_480 = 1u << 2,
    RTC_OPTIONS = 0x60008000u,
    PLL_OFF = 1u << 6 | 1u << 8 | 1u << 10,
    ANALOG_BUS = 0x6000E000u,   /* bits 7:0 block, 15:8 register, 23:16 data */
    BUS_WRITE = 1u << 24,
    BUS_BUSY = 1u << 25,
    BUS_COMMAND = 1u << 26,
    ANALOG_CONF = 0x6000E040u,
    CAL_HOLD = 1u << 2,
    CAL_RUN = 1u << 3,
    CAL_DONE = 1u << 24,
    ANALOG_GATE = 0x6000E044u,  /* a clear bit opens a block for reading */
    ANALOG_ENABLE = 0x6000E048u,
    PLL = 0x66,
    PLL_STATE = 8,
    PLL_GOOD = 0xc0,            /* locked, calibration ended, not out of range */
    REGULATORS = 0x6D,
    RTC_CODE = 4,               /* bits 4:0; bit 7 puts the code in force */
    DIGITAL_CODE = 6,
    REGULATOR_POWER = 13,
    BAND_GAP = 0x61,            /* every analog voltage follows it */
    BAND_GAP_FORCE = 5,         /* bit 6 puts register 6 in force */
    BAND_GAP_CODE = 6,
    RTC_DATE = 0x600081FCu,
    SLAVES_OFF = 63u << 13,
    BUS_POLLS = 10000,
    LIMIT_US = 1000,
};

static uint32_t gate(unsigned block)
{
    return block == PLL ? 1u << 17 : block == REGULATORS ? 1u << 14 : 1u << 22;
}

/* The answer of the analog bus, or -1 when it never comes. */
static int command(uint32_t word)
{
    wr(ANALOG_ENABLE, (rd(ANALOG_ENABLE) & 0xfffe000fu) | 0x0001fe00u);
    wr(ANALOG_BUS, word | BUS_COMMAND);
    for (unsigned i = 0; i < BUS_POLLS; ++i) {
        uint32_t v = rd(ANALOG_BUS);
        if (!(v & BUS_BUSY))
            return v >> 16 & 255;
    }
    return -1;
}

static int get(unsigned block, unsigned reg)
{
    wr(ANALOG_GATE, ~gate(block));
    return command(block | reg << 8);
}

/* Write the bits of the mask and see them there. */
static bool set(unsigned block, unsigned reg, unsigned mask, unsigned value)
{
    int old = get(block, reg);
    if (old < 0 ||
        command(block | reg << 8 | (((unsigned)old & ~mask) | value) << 16 | BUS_WRITE) < 0)
        return false;
    int seen = get(block, reg);
    return seen >= 0 && ((unsigned)seen & mask) == value;
}

/* How the factory test's record is written: each field is the distance from
 * a typical chip, as a sign and a size. Voltages are in tenths of a
 * millivolt. [external: ESP-IDF v6.1.1, the typical values in soc/rtc.h,
 * the units, the target and the margins in rtc_init.c] */
enum {
    DIGITAL_AT_20 = 10841,      /* the voltage at code 20 */
    RTC_AT_20 = 10181,
    AT_20_UNIT = 20,
    DIGITAL_STEP = 211,         /* the voltage of one code more */
    RTC_STEP = 198,
    TARGET = 13000,             /* the digital domain needs no more at 240 MHz */
    ABOVE_TESTED = 3,           /* codes over the one that passed the test */
    RTC_BELOW = 250,            /* what the RTC domain may lack to the digital one */
    CODE_LOW = 15,
    CODE_HIGH = 31,
};

static int offset(uint32_t word, unsigned low, unsigned bits)
{
    int size = (int)(word >> low & ((1u << (bits - 1)) - 1));
    return word >> (low + bits - 1) & 1 ? -size : size;
}

/* The lowest code that gives the voltage, the highest one when none does. */
static int code_for(int at20, int step, int voltage)
{
    int code = CODE_LOW;
    while (code < CODE_HIGH && at20 + (code - 20) * step < voltage)
        ++code;
    return code;
}

/* What this chip needs at 240 MHz: the digital code in bits 4:0, the RTC
 * code in 12:8, the trim of the band gap in 23:16. 0 without a usable
 * record. A voltage is never a guess, so the record must also have the trim
 * it was measured with. The product runs this from flash (boot/mapped.ld). */
unsigned s3_clock_codes(void)
{
    uint32_t k = rd(0x60007054), v = rd(0x60007058);
    unsigned trim = rd(0x6000706C) >> 13 & 255;
    if ((rd(0x6000706C) & 3) != 1 || !(rd(0x60007050) >> 24 & 7) || !trim)
        return 0;                       /* block version 1.1 or a later 1.x */
    int tested = (int)(v >> 11 & 31);   /* the code that passed the test */
    int at20 = DIGITAL_AT_20 + AT_20_UNIT * offset(v, 3, 8), step = DIGITAL_STEP + offset(k, 20, 7);
    int digital = code_for(at20, step, TARGET);
    if (digital > tested + ABOVE_TESTED)
        digital = tested + ABOVE_TESTED;
    if (digital < CODE_LOW)
        return 0;                       /* no tested code, or an implausible one */
    int voltage = at20 + (digital - 20) * step;
    int rtc = code_for(RTC_AT_20 + AT_20_UNIT * offset(k >> 27 | v << 5, 0, 8),
                       RTC_STEP + offset(k, 13, 7), voltage - RTC_BELOW);
    return trim << 16 | (unsigned)(rtc << 8 | digital);
}

/* Enough for 240 MHz before the clock goes up, as it dips then. */
static bool supply(unsigned code)
{
    if (!code)
        return false;
    int rtc = get(REGULATORS, RTC_CODE), digital = get(REGULATORS, DIGITAL_CODE);
    if (rtc < 0 || digital < 0 || !(rtc & digital & 0x80) ||
#ifdef S3_CLOCK_KEEP_BAND_GAP           /* a probe that takes the trim it finds, or none */
        (get(BAND_GAP, BAND_GAP_FORCE) & ~0xbf) != 64 ||
#else
        !set(BAND_GAP, BAND_GAP_CODE, 255, code >> 16) || !set(BAND_GAP, BAND_GAP_FORCE, 64, 64) ||
#endif
        !set(REGULATORS, REGULATOR_POWER, 0x0c, 0) ||
        !set(REGULATORS, RTC_CODE, 31, code >> 8 & 31) || !set(REGULATORS, DIGITAL_CODE, 31, code & 31))
        return false;
    wait_us(40);
    wr(RTC_DATE, rd(RTC_DATE) & ~(uint32_t)SLAVES_OFF);
    return true;
}

/* 40 MHz. False when the clock source does not move, as in the emulator. */
static bool crystal(void)
{
    uint32_t v = rd(SYSCLK) & ~(uint32_t)SOURCE;
    wr(SYSCLK, v);
    wr(SYSCLK, v & ~(uint32_t)DIVIDER);
    return !(rd(SYSCLK) & (SOURCE | DIVIDER));
}

/* The PLL at 480 MHz. The USB serial port runs from it all the time, so
 * it is never switched off, and a failure leaves the calibration open as
 * a reset does. */
static bool pll(void)
{
    wr(RTC_OPTIONS, rd(RTC_OPTIONS) & ~(uint32_t)PLL_OFF);
    wr(CPU_PERIOD, rd(CPU_PERIOD) | PLL_480);
    wr(ANALOG_CONF, rd(ANALOG_CONF) & ~(uint32_t)CAL_HOLD);
    wr(ANALOG_CONF, rd(ANALOG_CONF) | CAL_RUN);
    if (!set(PLL, 4, 0xff, 0x6b) || !set(PLL, 2, 0xff, 0x50) || !set(PLL, 3, 0xff, 0x08) ||
        !set(PLL, 5, 0x77, 0) || !set(PLL, 6, 0xff, 0x73) || !set(PLL, 9, 3, 3))
        return false;
    unsigned us = 0;
    while (!(rd(ANALOG_CONF) & CAL_DONE)) {
        if (++us > LIMIT_US)
            return false;
        wait_us(1);
    }
    wait_us(10);
    for (int state; (state = get(PLL, PLL_STATE)) < 0 || (state & 0xf0) != PLL_GOOD;) {
        if (state < 0 || ++us > LIMIT_US)
            return false;
        wait_us(1);
    }
    wr(ANALOG_CONF, rd(ANALOG_CONF) & ~(uint32_t)CAL_RUN);
    wr(ANALOG_CONF, rd(ANALOG_CONF) | CAL_HOLD);
    return true;
}

static unsigned now(void)
{
    return s3_clock_mhz(rd(SYSCLK), rd(CPU_PERIOD));
}

static unsigned start(unsigned code, bool rescue)
{
    if (!rescue && now() == 240)
        return 240;
    if (!crystal() || rescue)
        return now();
    uint32_t open = rd(ANALOG_GATE), enable = rd(ANALOG_ENABLE);
    /* The regulators carry 80 MHz as they are after power-on. */
    unsigned mhz = supply(code) ? 240 : 80;
    bool good = pll();
    wr(ANALOG_GATE, open);
    wr(ANALOG_ENABLE, enable);
    if (good) {
        wr(CPU_PERIOD, (rd(CPU_PERIOD) & ~(uint32_t)PERIOD) | (mhz == 240 ? 2 : 0));
        wr(SYSCLK, rd(SYSCLK) | FROM_PLL);
        if (now() != mhz)
            crystal();
    }
    return now();
}

unsigned s3_clock_switch(unsigned codes)
{
#ifdef S3_RECOVERY
    return start(codes, true);
#else
    return start(codes, false);
#endif
}

#endif
