/* Internal primitives for the outbound TLS 1.3 client. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../boot/loader/sha256.h"
#include "../vault.h"

static inline bool tls_equal(const uint8_t *a, const uint8_t *b, size_t n)
{
    uint8_t diff = 0;
    for (size_t i = 0; i < n; ++i)
        diff |= a[i] ^ b[i];
    return diff == 0;
}

static inline void tls_hash(const void *src, size_t size, uint8_t out[32])
{
    s3_sha256_t h;
    s3_sha256_begin(&h);
    s3_sha256_add(&h, src, size);
    s3_sha256_end(&h, out);
    vault_wipe(&h, sizeof h);
}

void tls_hmac(const uint8_t key[32], const uint8_t *text, size_t size, uint8_t out[32]);
void tls_chacha_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t header[5],
                     uint8_t *text, size_t size, uint8_t tag[16]);
bool tls_chacha_open(const uint8_t key[32], const uint8_t nonce[12], const uint8_t header[5],
                     uint8_t *text, size_t size, const uint8_t tag[16]);

typedef uint16_t fe_t[17];
typedef struct {
    uint8_t scalar[32];
    fe_t x, u, v, w, z, inverse;
    unsigned bit;
} tls_ladder_t;

/* Exactly 510 single-bit operations. Only read the result after completion. */
void tls_x_start(tls_ladder_t *job, const uint8_t key[32], const uint8_t point[32]);
bool tls_x_step(tls_ladder_t *job, unsigned budget);
bool tls_x_finish(tls_ladder_t *job, uint8_t result[32]);

enum { TLS_MODULUS = 256 };
typedef struct { uint8_t n[TLS_MODULUS]; } tls_rsa_t;

/* Public verification only. The supported key has e = 65537. */
bool tls_rsa_check(const tls_rsa_t *key, bool pss, const uint8_t hash[32],
                   const uint8_t signature[TLS_MODULUS]);
