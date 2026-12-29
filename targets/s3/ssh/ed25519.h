/* Ed25519, RFC 8032 sections 5.1.6 and 5.1.7, on the X25519 field
 * arithmetic of the TLS client. Signing takes the same time for every key:
 * no branch and no address depends on a secret, which make
 * test-s3-ssh-time checks in the code compiled for the chip. The check is cofactorless, as in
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

typedef struct {
    ed_point_t sum, more; /* the running sum, and with B once more */
    uint8_t h[64], key[32], r[32]; /* the hash of the seed, the public key and the nonce */
    uint16_t bit;
    uint8_t stage;
} ed_sign_t;

/* A signature in steps of up to budget bits, 512 in all. The message has to
 * stay as it is until the result. The public key is worked out again from
 * the seed and never taken from outside: two signatures of one message under
 * different public keys would give the private one away. */
void ed_sign_start(ed_sign_t *j, const uint8_t seed[32]);
bool ed_sign_step(ed_sign_t *j, const void *message, size_t size, unsigned budget);
/* False before the last step. Wipes the job. */
bool ed_sign_result(ed_sign_t *j, const void *message, size_t size, uint8_t key[32], uint8_t signature[64]);
/* The public key of a seed, in one go. */
void ed_public(const uint8_t seed[32], uint8_t key[32]);
