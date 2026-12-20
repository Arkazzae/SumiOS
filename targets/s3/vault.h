#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Exactly one app is mapped at a time. Never keep a pointer into it. */
bool s3_vault_pending(void);
void s3_vault_step(void);
void s3_vault_close(void);

/* The chip operates on complete blocks. The caller owns padding and the
 * intermediate digest, in wire order, between bursts of operations. */
void vault_acquire(void);
void vault_release(void);
bool vault_sha(bool sha1, bool start, uint8_t digest[32], const uint8_t block[64]);
bool vault_round(const uint32_t prefixes[2][8], uint32_t u[8]);
bool vault_aes_key(const uint8_t key[32]);
bool vault_aes(const uint8_t input[16], uint8_t output[16]);
bool vault_random(uint8_t *out, size_t size);

static inline void vault_wipe(void *p, size_t n)
{
    volatile uint8_t *bytes = p;
    while (n--)
        *bytes++ = 0;
}
