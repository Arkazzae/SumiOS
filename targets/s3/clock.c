/* The CPU clock at system start. Facts, sources and the reasons for this
 * order are in clock.md.
 *
 * s3_clock_start() and all it calls stay in RAM and name no address in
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
    BUS_POLLS = 10000,
    LIMIT_US = 1000,
};

static uint32_t gate(unsigned block)
{
    (void)block;
    return 1u << 17;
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
    int now = get(block, reg);
    return now >= 0 && ((unsigned)now & mask) == value;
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

static unsigned start(bool rescue)
{
    if (!rescue && now() == 240)
        return 240;
    if (!crystal() || rescue)
        return now();
    uint32_t open = rd(ANALOG_GATE), enable = rd(ANALOG_ENABLE);
    bool good = pll();
    wr(ANALOG_GATE, open);
    wr(ANALOG_ENABLE, enable);
    if (good) {
        /* 80 MHz, which the regulators carry as they are after power-on. */
        wr(CPU_PERIOD, rd(CPU_PERIOD) & ~(uint32_t)PERIOD);
        wr(SYSCLK, rd(SYSCLK) | FROM_PLL);
        if (now() != 80)
            crystal();
    }
    return now();
}

unsigned s3_clock_start(void)
{
#ifdef S3_RECOVERY
    return start(true);
#else
    return start(false);
#endif
}

#endif
