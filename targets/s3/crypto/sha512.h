/* SHA-384 and SHA-512, FIPS 180-4 sections 5.3.4, 5.3.5 and 6.4. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t state[8];
    uint64_t bytes;
    uint8_t block[128];
} s3_sha512_t;

/* digest holds 48 bytes for SHA-384 and 64 for SHA-512. */
void s3_sha512_begin(s3_sha512_t *hash, bool sha384);
void s3_sha512_add(s3_sha512_t *hash, const void *input, size_t size);
void s3_sha512_end(s3_sha512_t *hash, uint8_t *digest, size_t size);

/* Hook for the SHA accelerator: compress whole 128-byte blocks into the
 * state. sha512_soft.c is the portable version. */
void s3_sha512_blocks(uint64_t state[8], const uint8_t *blocks, size_t count);
