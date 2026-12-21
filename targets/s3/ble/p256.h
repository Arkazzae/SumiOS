/* The three P-256 operations LE Secure Connections needs (Vol 3 Part H
 * 2.3.5.6.1). Values are SEC 1 big-endian: a 32-octet scalar and a
 * 64-octet public key, X then Y, without the 0x04 prefix.
 *
 * Firmware has no implementation yet: the constant-time native module
 * provides these functions. Host tests link tests/ble_p256_openssl.c. */
#pragma once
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
