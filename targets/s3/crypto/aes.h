/* AES-128 and AES-256 encryption (FIPS 197) for counter modes. */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    unsigned rounds;
    uint32_t keys[15][8]; /* bitsliced round keys */
} s3_aes_t;

/* size is 16 or 32. */
void s3_aes_init(s3_aes_t *a, const uint8_t *key, size_t size);
/* Hook for the AES accelerator: XOR the keystream of counter, counter + 1,
 * ... into data. The last four bytes of counter count up, big-endian, and
 * hold the next value on return. aes_soft.c is the portable version. */
void s3_aes_ctr(const s3_aes_t *a, uint8_t counter[16], uint8_t *data, size_t size);
