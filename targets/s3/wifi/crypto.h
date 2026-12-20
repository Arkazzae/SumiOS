/* Software primitives for WPA2-PSK and CCMP. Portable C, no heap,
 * no secret-indexed branches in comparisons. The SHA-1 compression
 * function is a hook so the chip's SHA engine can replace it. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* FIPS 180-4 SHA-1. The state is five big-endian words. */
typedef void wifi_compress_t(uint32_t state[5], const uint8_t block[64]);
extern wifi_compress_t *wifi_sha1_compress;
void wifi_sha1_software(uint32_t state[5], const uint8_t block[64]);

typedef struct {
    uint32_t state[5];
    uint64_t length;
    uint8_t block[64];
} wifi_sha1_t;

void wifi_sha1_begin(wifi_sha1_t *s);
void wifi_sha1_add(wifi_sha1_t *s, const void *data, size_t size);
void wifi_sha1_end(wifi_sha1_t *s, uint8_t digest[20]);

/* RFC 2104 HMAC-SHA1. Keys longer than 64 bytes are hashed first. */
typedef struct {
    wifi_sha1_t inner;
    uint32_t outer[5];
} wifi_hmac_t;

void wifi_hmac_begin(wifi_hmac_t *h, const uint8_t *key, size_t size);
void wifi_hmac_add(wifi_hmac_t *h, const void *data, size_t size);
void wifi_hmac_end(wifi_hmac_t *h, uint8_t mac[20]);
void wifi_hmac(const uint8_t *key, size_t key_size, const void *data, size_t size,
               uint8_t mac[20]);

/* RFC 8018 PBKDF2-HMAC-SHA1. Each iteration costs two compressions.
 * The step form lets a cooperative scheduler spread the work out. */
typedef struct {
    uint32_t inner[5], outer[5], u[5], sum[5];
    uint8_t salt[36];
    uint8_t salt_size, block, blocks, tail;
    uint32_t left, rounds;
    uint8_t out[40];
} wifi_pbkdf2_t;

bool wifi_pbkdf2_begin(wifi_pbkdf2_t *p, const char *pass, size_t pass_size,
                       const uint8_t *salt, size_t salt_size, uint32_t rounds, size_t out_size);
/* Runs at most `budget` iterations. Returns true once the key is ready. */
bool wifi_pbkdf2_step(wifi_pbkdf2_t *p, uint32_t budget);
void wifi_pbkdf2(const char *pass, size_t pass_size, const uint8_t *salt, size_t salt_size,
                 uint32_t rounds, uint8_t *out, size_t out_size);

/* IEEE 802.11-2020 J.4.1: PMK from an 8 to 63 character passphrase. */
bool wifi_psk_begin(wifi_pbkdf2_t *p, const char *pass, const uint8_t *ssid, size_t ssid_size);

/* IEEE 802.11-2020 12.7.1.2 PRF-n, n = 8 * out_size. */
void wifi_prf(const uint8_t *key, size_t key_size, const char *label, const uint8_t *data,
              size_t data_size, uint8_t *out, size_t out_size);

/* FIPS 197 AES-128. Table-free S-box built once, no data-dependent loads
 * beyond the S-box lookups themselves. */
typedef struct {
    uint8_t rounds[176];
} wifi_aes_t;

void wifi_aes_key(wifi_aes_t *a, const uint8_t key[16]);
void wifi_aes_encrypt(const wifi_aes_t *a, const uint8_t in[16], uint8_t out[16]);
void wifi_aes_decrypt(const wifi_aes_t *a, const uint8_t in[16], uint8_t out[16]);

/* RFC 3394 key wrap with a 128-bit KEK. Sizes are multiples of 8, at
 * least 16. The wrapped form is 8 bytes longer. Unwrap checks the IV. */
bool wifi_wrap(const uint8_t kek[16], const uint8_t *in, size_t size, uint8_t *out);
bool wifi_unwrap(const uint8_t kek[16], const uint8_t *in, size_t size, uint8_t *out);

/* RFC 3610 CCM with a 13-byte nonce (L = 2) and an 8-byte tag, as CCMP uses. */
void wifi_ccm_seal(const wifi_aes_t *a, const uint8_t nonce[13], const uint8_t *aad,
                   size_t aad_size, uint8_t *data, size_t size, uint8_t tag[8]);
bool wifi_ccm_open(const wifi_aes_t *a, const uint8_t nonce[13], const uint8_t *aad,
                   size_t aad_size, uint8_t *data, size_t size, const uint8_t tag[8]);

bool wifi_equal(const void *a, const void *b, size_t size);
void wifi_wipe(void *p, size_t size);
