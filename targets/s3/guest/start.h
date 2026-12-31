#pragma once
/* Whether this start belongs to the guest. The first code of the system asks,
 * after the loader and before anything of the chip is set up.
 *
 * One word carries it over a restart: RTC_CNTL_STORE0_REG. Espressif's ROM
 * header (esp32s3/rom/rtc.h) lists STORE1 to STORE7 with an owner each and
 * STORE0 as reserved, and nothing in ESP-IDF touches it but a test of the
 * ULP. Power and the reset button clear the RTC domain and with it the word.
 * Resets of the CPU and of the digital core, deep sleep among them, keep it. */
#include <stdbool.h>
#include <stdint.h>

typedef enum { GUEST_ASKED = 1, GUEST_RUNS, GUEST_BACK } guest_word_t;
/* Why the system is back without anyone's reset, in the low half of GUEST_BACK. */
typedef enum {
    GUEST_BACK_STOPPED = 1, /* Three short runs in a row. */
    GUEST_BACK_TRIAL,       /* The system itself is on trial, or runs from slot B. */
    GUEST_BACK_RECORD,      /* No sound record, or an image that is not what it says. */
    GUEST_BACK_FLASH,       /* The flash or the memory did not hold. */
} guest_back_t;

typedef enum {
    GUEST_TO_SYSTEM,  /* Go on. */
    GUEST_TO_GUEST,
    GUEST_TO_RESTART, /* Reset the whole digital part, then go on. */
} guest_way_t;

enum {
    GUEST_STARTS = 3,
    /* The clock of the RTC, in 65536 ticks: 0.5 s on the usual oscillator of
     * 136 kHz, 2 s on a crystal of 32 kHz. A run this long was no failed start. */
    GUEST_SETTLED = 64,
};

/* 31:20 a tag, 19:18 guest_word_t, 17:16 the starts so far, 15:0 when or why. */
static inline uint32_t guest_word_make(guest_word_t kind, unsigned starts, uint32_t low)
{
    return 0x5b700000u | (uint32_t)kind << 18 | (starts & 3) << 16 | (low & 0xffff);
}

/* cause is the chip's reason for this start, now the clock above. next is
 * what the word has to hold from here on. */
guest_way_t guest_next(uint32_t word, uint32_t cause, uint32_t now, uint32_t *next);

#ifdef __XTENSA__
#define GUEST_STORE (*(volatile uint32_t *)0x60008050)
/* A restart by ESP-IDF can leave the RTC watchdog running across a
 * CPU reset. Stop it before an interactive wait or handing over. */
static inline void guest_watchdog_stop(void)
{
    volatile uint32_t *key = (volatile uint32_t *)0x600080b0;
    *key = 0x50d83aa1;
    *(volatile uint32_t *)0x60008098 = 0;
    *key = 0;
}

/* From start.S. Does not come back when the guest starts. */
void s3_guest_boot(void);
/* The next restart starts the guest in flash, once. */
static inline void s3_guest_ask(void)
{
    GUEST_STORE = guest_word_make(GUEST_ASKED, 0, 0);
}
/* Why the last start of the guest ended here, or 0. */
static inline guest_back_t s3_guest_back(void)
{
    uint32_t word = GUEST_STORE;
    return (word & 0xfffc0000u) == guest_word_make(GUEST_BACK, 0, 0) ? (guest_back_t)(word & 0xffff) : (guest_back_t)0;
}
/* The owner has read it. */
static inline void s3_guest_seen(void)
{
    GUEST_STORE = 0;
}
#else
/* A test's own. */
void guest_watchdog_stop(void);
void s3_guest_ask(void);
guest_back_t s3_guest_back(void);
void s3_guest_seen(void);
#endif
