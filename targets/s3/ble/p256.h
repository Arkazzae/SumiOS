/* The three P-256 operations LE Secure Connections needs (Vol 3 Part H
 * 2.3.5.6.1). Values are SEC 1 big-endian: a 32-octet scalar and a
 * 64-octet public key, X then Y, without the 0x04 prefix.
 *
 * p256.c implements them on the constant-time curve arithmetic of
 * ../crypto/ec.c, in firmware and in host tests alike. Secret scalars
 * take the same time whatever their value. tests/ble_p256_openssl.c is
 * only an oracle that the host tests compare against.
 *
 * A scalar multiplication is long for a cooperative system, so the
 * Security Manager uses the job form and advances it a budget at a time
 * from ble_poll. The plain functions run a job to the end in one call. */
#pragma once
#include "../crypto/ec.h"
#include <stdbool.h>
#include <stdint.h>

/* The public key for a secret scalar. False if the scalar is zero or not
 * below the group order; the caller then draws another one. */
bool ble_p256_public(const uint8_t secret[32], uint8_t public_key[64]);
/* Whether both coordinates are below p and the point is on the curve. */
bool ble_p256_valid(const uint8_t public_key[64]);
/* The X coordinate of secret × public_key. Validates public_key first and
 * fails for an invalid key or the point at infinity. */
bool ble_p256_shared(const uint8_t secret[32], const uint8_t public_key[64], uint8_t x[32]);

/* What the Security Manager spends on each ble_poll, in 32-bit
 * multiply-adds, as the TLS client's TLS_BUDGET: 13 ladder bits, since
 * a step finishes the bit it starts. */
enum { BLE_P256_BUDGET = 40000 };

/* The same work in steps. A job holds the secret scalar until its result
 * is taken or it is cleared. All zero is a cleared job. */
typedef struct {
    ec_job_t ec;
    bool shared;
} ble_p256_job_t;

/* Each start checks its inputs as the plain function does and returns
 * false, with the job cleared, if they are refused. */
bool ble_p256_public_start(ble_p256_job_t *j, const uint8_t secret[32]);
bool ble_p256_shared_start(ble_p256_job_t *j, const uint8_t secret[32],
                           const uint8_t public_key[64]);
/* Spends about budget 32-bit multiply-adds; one ladder bit costs 3,328.
 * True once the job is finished, or if it holds nothing. */
bool ble_p256_step(ble_p256_job_t *j, unsigned budget);
/* The public key (64 octets) or the shared X (32 octets), depending on
 * how the job started. Clears the job. */
bool ble_p256_result(ble_p256_job_t *j, uint8_t *out);
void ble_p256_clear(ble_p256_job_t *j);
