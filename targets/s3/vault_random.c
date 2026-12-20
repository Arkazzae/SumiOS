/* ESP32-S3 TRM chapters 25 and 39. There is no radio entropy in this
 * build. Run the digital ADCs on internal channels for the whole request
 * and keep the independent RC clock running while reading the RNG. */
#include "vault.h"
#include "battery.h"
#include "boot/loader/sha256.h"
#include <string.h>

#ifndef S3_RANDOM_MODEL
#include "clock.h"
#define RNG_REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
extern void rom_analog_write(uint8_t, uint8_t, uint8_t, uint8_t, uint8_t, uint8_t);
extern uint8_t rom_analog_read(uint8_t, uint8_t, uint8_t, uint8_t, uint8_t);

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
#define CLOCKS ((2u << 21) | BIT(20) | 3u)
#define INTERNAL 0xafffffu
#define ADC(off) RNG_REG(0x60040000u + (off))
#define SENSE(off) RNG_REG(0x60008800u + (off))
#define LENGTH(a) (sizeof (a) / sizeof (a)[0])

static bool collect(uint8_t *out, size_t size)
{
    /* Space the reads by 100 us. Condition 512 bits per output block.
     * A stuck source or a lost conversion clock aborts the whole request. */
    settle(500);
    uint32_t previous = RNG_REG(0x6003507c);
    while (size) {
        s3_sha256_t h;
        uint8_t digest[32];
        s3_sha256_begin(&h);
        for (unsigned i = 0; i < 16; ++i) {
            settle(100);
            uint32_t word = RNG_REG(0x6003507c);
            if (previous == word || ADC(0x04) != TRIGGER || ADC(0x70) != CLOCKS) {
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

bool vault_random(uint8_t *out, size_t size)
{
    s3_battery_yield();
    /* The scheduler cannot dispatch another ADC user during this call.
     * Restore powered peripherals before putting their clocks back. */
    static const uint32_t gates[] = {
        0x60026014, 0x60008074, 0x600c0018, 0x600c0020, 0x6000e044, 0x6000e048,
    };
    static const uint32_t config[] = {
        0x60008904, 0x6000883c, 0x60008810, 0x60008834, 0x60040070,
        0x60040000, 0x60040018, 0x60040028, 0x60040038, 0x6004003c, 0x60040004,
    };
    uint32_t saved[LENGTH(gates)], before[LENGTH(config)];
    for (unsigned i = 0; i < LENGTH(gates); ++i)
        saved[i] = RNG_REG(gates[i]);
    RNG_REG(0x60026014) |= BIT(15);
    RNG_REG(0x60008074) |= BIT(10);
    RNG_REG(0x600c0018) |= BIT(28);
    RNG_REG(0x600c0020) &= ~BIT(28);
    RNG_REG(0x6000e044) &= ~BIT(18);
    RNG_REG(0x6000e048) |= BIT(16);
    for (unsigned i = 0; i < LENGTH(config); ++i)
        before[i] = RNG_REG(config[i]);

    bool ok = false;
    uint8_t ref = rom_analog_read(0x69, 1, 7, 4, 0);
    if (!(ADC(0x04) & BIT(24)) && ref <= 31 &&
        (RNG_REG(0x60026014) & BIT(15)) && (RNG_REG(0x60008074) & BIT(10))) {
        SENSE(0x104) |= 3u << 30;
        SENSE(0x3c) |= 3u << 29;
        rom_analog_write(0x69, 1, 7, 4, 0, 0x14);
        SENSE(0x10) |= BIT(31);
        SENSE(0x34) &= ~BIT(31);
        ADC(0x70) = CLOCKS;
        ADC(0x00) = DIGITAL | BIT(23) | BIT(24);
        ADC(0x00) = DIGITAL;
        ADC(0x18) = ADC(0x28) = INTERNAL;
        ADC(0x38) &= ~(BIT(12) | BIT(5));
        ADC(0x3c) = (13u << 19) | (13u << 14);
        ADC(0x04) = TRIGGER;
        ok = rom_analog_read(0x69, 1, 7, 4, 0) == 0x14 &&
             (ADC(0x00) & DIGITAL) == DIGITAL && ADC(0x18) == INTERNAL &&
             ADC(0x28) == INTERNAL && collect(out, size);
        ADC(0x04) &= ~BIT(24);
        rom_analog_write(0x69, 1, 7, 4, 0, ref);
        ok = rom_analog_read(0x69, 1, 7, 4, 0) == ref && ok;
        for (unsigned i = LENGTH(config); i; --i)
            RNG_REG(config[i - 1]) = before[i - 1];
    }
    for (unsigned i = LENGTH(gates); i; --i)
        RNG_REG(gates[i - 1]) = saved[i - 1];
    return ok;
}
