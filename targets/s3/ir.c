/* ESP32-S3 TRM ch. 37. RMT0 owns one 48-word bank. The carrier and
 * the complete pulse train run in hardware while the scheduler works. */
#include "ir.h"
#include "app.h"
#include "board/pins.h"
#include "clock.h"
#include "sumios/devices.h"
#include <string.h>

_Static_assert(PIN_IR == 44, "ADV IR transmitter on U0RXD");
enum {
    GATE = 1u << 9, LED = 1u << (PIN_IR - 32), SIGNAL = 81,
    TX_END = 1, TX_ERROR = 1u << 4, START = 1, STOP = 1u << 7,
    APPLY = 1u << 24, IDLE_LOW = 1u << 6, CARRIER = 7u << 20,
    CHANNEL = CARRIER | (1u << 16) | (40u << 8) | IDLE_LOW,
    /* 40 MHz crystal, divide by one, direct RAM access. */
    SOURCE = (1u << 26) | (3u << 24) | (1u << 3) | (1u << 1) | 1u,
};

#ifdef S3_IR_MODEL
#define TICKS_US 40
static struct {
    uint32_t clock, reset, pad, gpio[0x620 / 4], rmt[0x8c0 / 4], cycles;
} ir_model;
#define CLOCK_ENABLE ir_model.clock
#define RESET_ENABLE ir_model.reset
#define MUX ir_model.pad
#define GPIO(off) ir_model.gpio[(off) / 4]
#define RMT(off) ir_model.rmt[(off) / 4]
static uint32_t cycles(void) { return ir_model.cycles; }
#else
#define TICKS_US s3_ticks_us
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define CLOCK_ENABLE REG(0x600c0018u)
#define RESET_ENABLE REG(0x600c0020u)
#define MUX REG(0x60009004u + 4 * PIN_IR)
#define GPIO(off) REG(0x60004000u + (off))
#define RMT(off) REG(0x60016000u + (off))
static uint32_t cycles(void)
{
    uint32_t value;
    __asm__ volatile ("rsr.ccount %0" : "=a"(value) :: "memory");
    return value;
}
#endif
#define ROUTE GPIO(0x554u + 4 * PIN_IR)
#define WORD(i) RMT(0x800u + 4 * (i))

static struct {
    uint32_t clock, reset, pad, route, start;
    bool active;
} tx;

static uint32_t pulse(unsigned high, unsigned low)
{
    return high | (1u << 15) | (low << 16);
}

void s3_ir_close(void)
{
    if (!tx.active)
        return;
#ifndef S3_IR_UNROUTED
    GPIO(0x34) = LED;
    MUX = tx.pad;
    ROUTE = tx.route;
#endif
    RMT(0x20) = CHANNEL | STOP | APPLY;
    RMT(0x7c) = TX_END | TX_ERROR;
    RESET_ENABLE |= GATE;
    RESET_ENABLE = (RESET_ENABLE & ~GATE) | tx.reset;
    CLOCK_ENABLE = (CLOCK_ENABLE & ~GATE) | tx.clock;
    tx.active = false;
}

enum s3_ir_state s3_ir_poll(void)
{
    if (!tx.active)
        return IR_IDLE;
    uint32_t flags = RMT(0x70);
    if (!(flags & (TX_END | TX_ERROR)) && cycles() - tx.start < 100000u * TICKS_US)
        return IR_BUSY;
    s3_ir_close();
    return (flags & (TX_END | TX_ERROR)) == TX_END ? IR_SENT : IR_ERROR;
}

bool os_ir(uint8_t address, uint8_t command, bool samsung)
{
    if (strcmp(s3_app_id(), "remote") || s3_ir_poll() == IR_BUSY)
        return false;
#ifndef S3_IR_UNROUTED
    if (GPIO(0x2c) & LED)
        return false;
    tx.pad = MUX;
    tx.route = ROUTE;
#endif
    tx.clock = CLOCK_ENABLE & GATE;
    tx.reset = RESET_ENABLE & GATE;
    CLOCK_ENABLE |= GATE;
    RESET_ENABLE |= GATE;
    RESET_ENABLE &= ~GATE;
    RMT(0xc0) = SOURCE;
    RMT(0x78) = 0;
    RMT(0x20) = CHANNEL;
    /* 351 clocks high, 702 low. Modulate only the high intervals. */
    RMT(0x80) = (350u << 16) | 701;
    RMT(0x20) = CHANNEL | APPLY;
    RMT(0xc8) = 1;
    RMT(0x20) = CHANNEL | 2;
    RMT(0x20) = CHANNEL;

    uint8_t bytes[4] = {address, samsung ? address : 255 - address, command, 255 - command};
    WORD(0) = pulse(samsung ? 4500 : 9000, 4500);
    for (unsigned i = 0; i < 32; ++i)
        WORD(i + 1) = pulse(560, (bytes[i / 8] >> (i % 8)) & 1 ? 1690 : 560);
    WORD(33) = pulse(560, 0); /* A zero duration terminates the transmission. */
    RMT(0x7c) = TX_END | TX_ERROR;
#ifndef S3_IR_UNROUTED
    ROUTE = (1u << 10) | SIGNAL;
    MUX = (1u << 12) | (2u << 10);
    GPIO(0x30) = LED;
#endif
    tx.active = true;
    tx.start = cycles();
    RMT(0x20) = CHANNEL | START;
    return true;
}
