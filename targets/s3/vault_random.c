/* ESP32-S3 TRM chapters 25 and 39. Do not count on radio entropy: the
 * radio may be off. Run the digital ADCs on internal channels for the whole
 * request and keep the independent RC clock running while reading the RNG.
 * Not for an interrupt: it takes about 2.5 ms and owns the analog bus
 * (radio/phy/analog.h) and both ADCs until it returns. */
#include "vault.h"
#include "battery.h"
#include "boot/loader/sha256.h"
#include "clock.h"
#include "radio/phy/analog.h"
#include "vendor/on.h"
#include <string.h>
#if S3_VENDOR_ON
#include "vendor/across.h"
#endif

#ifndef S3_RANDOM_MODEL
#define RNG_REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define RNG_IO NULL

static inline unsigned count(void)
{
    unsigned v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return v;
}

static void settle(unsigned us)
{
    unsigned start = count();
    while (count() - start < us * s3_ticks_us) {}
}
#endif

#define BIT(n) (1u << (n))
#define TRIGGER (BIT(24) | (70u << 12) | BIT(11))
#define DIGITAL (BIT(25) | (3u << 7) | BIT(6) | BIT(3))
/* The APB clock over this divider plus one, then over the 3 in DIGITAL,
 * clocks the converters. 5 MHz is their limit. It stays at 3.3 MHz whether
 * the APB clock has 40 MHz from the crystal or 80 MHz from the PLL. */
#define CLOCKS ((2u << 21) | BIT(20) | (s3_ticks_us == 40 ? 3u : 7u))
#define INTERNAL 0xafffffu
#define ADC(off) RNG_REG(0x60040000u + (off))
#define SENSE(off) RNG_REG(0x60008800u + (off))
#define LENGTH(a) (sizeof (a) / sizeof (a)[0])

/* Block 0x69 register 7, bits 4 to 0: the reference (bit 4) and the
 * temperature sensor's output (bit 2) to the ADCs, the RTC inputs off. */
enum { INPUTS = 7, INPUTS_MASK = 0x1f, NOISE = 0x14 };

static bool set_inputs(analog_t *bus, uint8_t want)
{
    analog_write(bus, BLOCK_SAR, INPUTS, want);
    return analog_read(bus, BLOCK_SAR, INPUTS) == want && !bus->timed_out;
}

#if S3_VENDOR_ON
static uint32_t noise;  /* the radio's state if that is the source, not the converters below */
#define LIVES (noise ? vx_radio_state() == noise : ADC(0x04) == TRIGGER && ADC(0x70) == CLOCKS)
#endif

static bool collect(uint8_t *out, size_t size)
{
    /* Space the reads by 100 us. Condition 512 bits per output block.
     * A stuck source or a lost conversion clock aborts the whole request. */
    settle(500);
    uint32_t previous = RNG_REG(0x6003507c);
#if S3_VENDOR_ON
    if (!LIVES)     /* the radio turned while this waited */
        return false;
#endif
    while (size) {
        s3_sha256_t h;
        uint8_t digest[32];
        s3_sha256_begin(&h);
        for (unsigned i = 0; i < 16; ++i) {
            settle(100);
            uint32_t word = RNG_REG(0x6003507c);
#if S3_VENDOR_ON
            if (previous == word || !LIVES) {
#else
            if (previous == word || ADC(0x04) != TRIGGER || ADC(0x70) != CLOCKS) {
#endif
                vault_wipe(&h, sizeof h);
                return false;
            }
            s3_sha256_add(&h, &word, sizeof word);
            previous = word;
        }
        s3_sha256_end(&h, digest);
        size_t used = size > sizeof digest ? sizeof digest : size;
        memcpy(out, digest, used);
        vault_wipe(&h, sizeof h);
        vault_wipe(digest, sizeof digest);
        size -= used;
        out += used;
    }
    return true;
}

#if S3_VENDOR_ON
static bool by_converters(uint8_t *out, size_t size)
#else
bool vault_random(uint8_t *out, size_t size)
#endif
{
    s3_battery_yield();
    /* The scheduler cannot dispatch another ADC user during this call.
     * Restore powered peripherals before putting their clocks back. */
    static const uint32_t gates[] = {
        0x60026014, 0x60008074, 0x600c0018, 0x600c0020, ANALOG_GATE, ANALOG_ENABLE,
    };
    static const uint32_t config[] = {
        0x60008904, 0x6000883c, 0x60008810, 0x60008834, 0x60040070,
        0x60040000, 0x60040018, 0x60040028, 0x60040038, 0x6004003c, 0x60040004,
    };
    uint32_t saved[LENGTH(gates)], before[LENGTH(config)];
    /* The first is the modem's clocks. A closed driver on CPU1 opens others of
     * them, so the generator's stays open then. */
    enum { RESTORED = S3_VENDOR_ON ? 1 : 0 };
    for (unsigned i = 0; i < LENGTH(gates); ++i)
        saved[i] = RNG_REG(gates[i]);
    RNG_REG(0x60026014) |= BIT(15);
    RNG_REG(0x60008074) |= BIT(10);
    RNG_REG(0x600c0018) |= BIT(28);
    RNG_REG(0x600c0020) &= ~BIT(28);
    for (unsigned i = 0; i < LENGTH(config); ++i)
        before[i] = RNG_REG(config[i]);

    bool ok = false;
    analog_t bus = {.io = RNG_IO};
    uint8_t inputs = analog_read(&bus, BLOCK_SAR, INPUTS);
    if (!(ADC(0x04) & BIT(24)) && !bus.timed_out &&
        (RNG_REG(0x60026014) & BIT(15)) && (RNG_REG(0x60008074) & BIT(10))) {
        SENSE(0x104) |= 3u << 30;
        SENSE(0x3c) |= 3u << 29;
        bool set = set_inputs(&bus, (inputs & ~INPUTS_MASK) | NOISE);
        SENSE(0x10) |= BIT(31);
        SENSE(0x34) &= ~BIT(31);
        ADC(0x70) = CLOCKS;
        ADC(0x00) = DIGITAL | BIT(23) | BIT(24);
        ADC(0x00) = DIGITAL;
        ADC(0x18) = ADC(0x28) = INTERNAL;
        ADC(0x38) &= ~(BIT(12) | BIT(5));
        ADC(0x3c) = (13u << 19) | (13u << 14);
        ADC(0x04) = TRIGGER;
        ok = set && (ADC(0x00) & DIGITAL) == DIGITAL && ADC(0x18) == INTERNAL &&
             ADC(0x28) == INTERNAL && collect(out, size);
        ADC(0x04) &= ~BIT(24);
        ok = set_inputs(&bus, inputs) && ok;
        for (unsigned i = LENGTH(config); i; --i)
            RNG_REG(config[i - 1]) = before[i - 1];
    }
    for (unsigned i = LENGTH(gates); i > RESTORED; --i)
        RNG_REG(gates[i - 1]) = saved[i - 1];
    return ok;
}

#if S3_VENDOR_ON
/* The closed radio driver on CPU1. While its radio is on, the noise of that
 * feeds the generator, and the converters are the PHY's. While it is off, they
 * are taken as above and CPU1 waits for the bus, 2.3 ms at most: hence only 32
 * bytes at a time. While the PHY starts or stops there is no sure source, so
 * this waits by the clock, 100 ms at most for the whole request. The start
 * takes 35 ms. */
enum { PIECE = 32, TRIES = 16, TURNING_MS = 100 };

bool vault_random(uint8_t *out, size_t size)
{
    for (unsigned failed = 0, turning = 0; size;) {
        size_t n = size > PIECE ? PIECE : size;
        bool ok = false;
        uint32_t radio = vx_radio_state();
        if ((radio & VX_RADIO) == VX_RADIO_TURNS) {
            if (++turning > TURNING_MS)
                return false;
            settle(1000);
            continue;
        }
        noise = 0;
        if ((radio & VX_RADIO) == VX_RADIO_ON) {
            noise = radio;
            ok = collect(out, n);
        } else if (vx_bus_try(1000 * s3_ticks_us)) {
            /* CPU1 has to take the bus to start the radio. */
            if (vx_radio_state() == radio)
                ok = by_converters(out, n);
            vx_bus_give();
            settle(1);                  /* so that CPU1 gets it before the next piece */
        }
        if (ok) {
            out += n;
            size -= n;
        } else if (++failed == TRIES) {
            return false;
        } else {
            settle(1000);
        }
    }
    return true;
}
#endif
