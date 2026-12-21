/* Ed25519 signature verification, RFC 8032 section 5.1.7, on the X25519
 * field arithmetic of the TLS client. The check is cofactorless, as in
 * OpenSSH: [S]B - [k]A must encode to the R of the signature. A public key
 * or S that is not canonical is refused. Verification handles no secret,
 * so it runs in variable time. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../tls/crypto.h"

typedef struct {
    fe_t x, y, z, t;
} ed_point_t;

typedef struct {
    ed_point_t sum, base, minus, both; /* the running sum, B, -A and B - A */
    uint8_t r[32], s[32], k[32];
    uint16_t bit;
    uint8_t stage;
} ed_verify_t;

/* Decodes the key, checks S < L and hashes R, A and the message. False
 * when the key or the signature cannot be valid. */
bool ed_verify_start(ed_verify_t *v, const uint8_t key[32], const uint8_t signature[64], const void *message,
                     size_t size);
/* Up to budget bits of the double scalar multiplication. True when done. */
bool ed_verify_step(ed_verify_t *v, unsigned budget);
bool ed_verify_result(ed_verify_t *v);

#ifdef ED25519_SIGN
/* Tests only: signing in variable time, for a test server's host key and
 * the test-only public key login. Never link this in a release. */
void ed_public(const uint8_t seed[32], uint8_t key[32]);
void ed_sign(const uint8_t seed[32], const void *message, size_t size, uint8_t signature[64]);
#endif
