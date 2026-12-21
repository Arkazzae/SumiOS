/* AES-GCM with 96-bit nonces and 128-bit tags, NIST SP 800-38D. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void s3_gcm_seal(const uint8_t *key, size_t key_size, const uint8_t nonce[12], const uint8_t *aad,
                 size_t aad_size, uint8_t *text, size_t size, uint8_t tag[16]);
/* Checks the tag first and leaves text unchanged on failure. */
bool s3_gcm_open(const uint8_t *key, size_t key_size, const uint8_t nonce[12], const uint8_t *aad,
                 size_t aad_size, uint8_t *text, size_t size, const uint8_t tag[16]);
