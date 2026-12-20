#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct {
    uint32_t state[8];
    uint64_t bytes;
    uint8_t block[64];
} s3_sha256_t;

void s3_sha256_begin(s3_sha256_t *hash);
void s3_sha256_add(s3_sha256_t *hash, const void *input, size_t size);
void s3_sha256_end(s3_sha256_t *hash, uint8_t digest[32]);
