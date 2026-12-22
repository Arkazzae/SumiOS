/* ESP32-S3 TRM, SHA and AES accelerators in single-block mode.
 * Only the foreground task uses these peripherals. No DMA or key slots.
 * The SHA engine accepts a saved H state when continuing a message. */
#include "vault.h"
#include <string.h>

#define CLOCK (*(volatile uint32_t *)0x600c001cu)
#define RESET (*(volatile uint32_t *)0x600c0024u)
#define SHA ((volatile uint32_t *)0x6003b000u)
#define AES ((volatile uint32_t *)0x6003a000u)

/* Other bits of the two registers belong to other drivers, such as the GDMA's. */
enum { ENGINES = 6, DEPENDENTS = (1 << 4) | (1 << 5), OURS = ENGINES | DEPENDENTS };
static uint32_t clocks, resets;

void vault_acquire(void)
{
    clocks = CLOCK;
    resets = RESET;
    CLOCK |= ENGINES;
    /* The digital signature and HMAC reset lines also hold the engines. */
    RESET |= ENGINES;
    RESET &= ~(ENGINES | DEPENDENTS);
}

void vault_release(void)
{
    for (unsigned i = 0; i < 16; ++i) {
        SHA[0x40 / 4 + i] = 0;
        SHA[0x80 / 4 + i] = 0;
        if (i < 12)
            AES[i] = 0;
    }
    RESET |= ENGINES;
    RESET = (RESET & ~(uint32_t)OURS) | (resets & OURS);
    CLOCK = (CLOCK & ~(uint32_t)ENGINES) | (clocks & ENGINES);
}

static bool idle(volatile uint32_t *reg)
{
    for (unsigned i = 0; i < 4096; ++i)
        if (!*reg)
            return true;
    return false;
}

static void load(volatile uint32_t *reg, const uint8_t *data, unsigned words)
{
    for (unsigned i = 0; i < words; ++i) {
        uint32_t v;
        memcpy(&v, data + 4 * i, 4);
        reg[i] = v;
    }
}

static void readback(uint8_t *data, volatile uint32_t *reg, unsigned words)
{
    for (unsigned i = 0; i < words; ++i) {
        uint32_t v = reg[i];
        memcpy(data + 4 * i, &v, 4);
    }
}

bool vault_sha(bool sha1, bool start, uint8_t digest[32], const uint8_t block[64])
{
    unsigned words = sha1 ? 5 : 8;
    SHA[0] = sha1 ? 0 : 2;
    if (!start)
        load(SHA + 0x40 / 4, digest, words);
    load(SHA + 0x80 / 4, block, 16);
    SHA[(start ? 0x10 : 0x14) / 4] = 1;
    if (!idle(SHA + 0x18 / 4))
        return false;
    readback(digest, SHA + 0x40 / 4, words);
    return true;
}

/* PBKDF2 U2 and later always hash exactly 32 bytes after each HMAC
 * prefix. Use aligned words directly instead of copying each through
 * the generic unaligned byte interface 1.2 million times. */
bool vault_round(const uint32_t prefixes[2][8], uint32_t u[8])
{
    SHA[0] = 2;
    for (unsigned half = 0; half < 2; ++half) {
        for (unsigned i = 0; i < 8; ++i) {
            SHA[0x40 / 4 + i] = prefixes[half][i];
            SHA[0x80 / 4 + i] = u[i];
        }
        SHA[0x80 / 4 + 8] = 0x80;
        for (unsigned i = 9; i < 15; ++i)
            SHA[0x80 / 4 + i] = 0;
        SHA[0x80 / 4 + 15] = 0x00030000; /* 768 bits, big endian */
        SHA[0x14 / 4] = 1;
        if (!idle(SHA + 0x18 / 4))
            return false;
        uint32_t any = 0;
        for (unsigned i = 0; i < 8; ++i) {
            u[i] = SHA[0x40 / 4 + i];
            any |= u[i];
        }
        if (!any)
            return false;
    }
    return true;
}

bool vault_aes_key(const uint8_t key[32])
{
    AES[0x90 / 4] = 0; /* Typical AES, no DMA */
    AES[0x40 / 4] = 2; /* 256-bit encryption */
    load(AES, key, 8);
    return AES[0x40 / 4] == 2;
}

bool vault_aes(const uint8_t input[16], uint8_t output[16])
{
    load(AES + 0x20 / 4, input, 4);
    AES[0x48 / 4] = 1;
    if (!idle(AES + 0x4c / 4))
        return false;
    readback(output, AES + 0x30 / 4, 4);
    return AES[0x40 / 4] == 2;
}
