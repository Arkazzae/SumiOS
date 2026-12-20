/* Services for the Passwords app. Keys and freshly generated values are
 * always binary. AES-256-GCM appends a 16-byte tag to the ciphertext. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
enum { OS_KDF_ROUNDS = 600000, OS_VAULT_LIMIT = 16384 };
bool os_entropy(uint8_t *out, size_t bytes);
/* PBKDF2-HMAC-SHA256. Only one job may run. Poll for 1 (done), 0 (running),
 * or -1 (failed). Leaving the app discards the result. */
bool os_derive(const char *passphrase, const uint8_t salt[16]);
int os_derived(uint8_t key[32]);
bool os_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *plain, size_t bytes,
             uint8_t *out);
bool os_unseal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *input, size_t bytes,
               uint8_t *plain);
bool os_totp_mac(const uint8_t *key, size_t size, const uint8_t counter[8], uint8_t mac[20]);
