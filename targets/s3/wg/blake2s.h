/* BLAKE2s (RFC 7693) and the hash constructions WireGuard builds on it:
 * HMAC-BLAKE2s (RFC 2104, 64-byte blocks) and the HKDF chain KDF1..KDF3
 * with an empty info string (RFC 5869). */
#pragma once
#include <stddef.h>
#include <stdint.h>

enum { BLAKE2S_BLOCK = 64, BLAKE2S_OUT = 32 };

typedef struct {
    uint32_t h[8], t[2];
    uint8_t buffer[BLAKE2S_BLOCK];
    uint8_t used, out;
} blake2s_t;

/* An output of 1 to 32 bytes, keyed with 0 to 32 bytes (NULL for none). */
void blake2s_begin(blake2s_t *b, size_t out, const uint8_t *key, size_t key_size);
void blake2s_add(blake2s_t *b, const void *data, size_t size);
void blake2s_end(blake2s_t *b, uint8_t *out);
/* HASH(a || b) with 32 bytes out. b may be NULL when its size is 0. */
void blake2s_hash2(uint8_t out[32], const void *a, size_t a_size, const void *b, size_t b_size);
/* MAC(key, data): keyed BLAKE2s with 16 bytes out. Keys of 32 bytes for
 * mac1, 16 for the cookie in mac2. */
void blake2s_mac(uint8_t out[16], const uint8_t *key, size_t key_size, const void *data, size_t size);
/* HMAC-BLAKE2s, 32 bytes out. */
void blake2s_hmac(uint8_t out[32], const uint8_t *key, size_t key_size, const void *data, size_t size);
/* KDFn(key, input): n of the outputs, each 32 bytes. Unused outputs may be NULL. */
void blake2s_kdf(const uint8_t key[32], const void *input, size_t size, uint8_t *t1, uint8_t *t2,
                 uint8_t *t3);
/* Clear memory the compiler may not drop. */
void wg_wipe(void *p, size_t size);
