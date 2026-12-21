/* What AKM 8 (SAE) and management frame protection add to crypto.h:
 * HMAC-SHA256, the 802.11 KDF, AES-128-CMAC and BIP. */
#pragma once
#include "crypto.h"
#include "../boot/loader/sha256.h"

/* RFC 2104 HMAC-SHA256. Keys longer than 64 bytes are hashed first. */
typedef struct {
    s3_sha256_t inner, outer;
} wifi_hmac256_t;

void wifi_hmac256_begin(wifi_hmac256_t *h, const uint8_t *key, size_t size);
void wifi_hmac256_add(wifi_hmac256_t *h, const void *data, size_t size);
void wifi_hmac256_end(wifi_hmac256_t *h, uint8_t mac[32]);

/* IEEE 802.11-2020 12.7.1.6.2 KDF-SHA256, length 8 * out_size bits. */
void wifi_kdf(const uint8_t key[32], const char *label, const uint8_t *context, size_t context_size,
              uint8_t *out, size_t out_size);

/* RFC 4493 AES-128-CMAC over data that comes in pieces. */
typedef struct {
    wifi_aes_t aes;
    uint8_t x[16], last[16];
    uint8_t used;
} wifi_cmac_t;

void wifi_cmac_begin(wifi_cmac_t *c, const uint8_t key[16]);
void wifi_cmac_add(wifi_cmac_t *c, const void *data, size_t size);
void wifi_cmac_end(wifi_cmac_t *c, uint8_t mac[16]);

/* BIP-CMAC-128 (12.5.4): checks the management MIC element that ends a
 * group-addressed robust management frame. `*ipn` is the last packet
 * number accepted and moves only for a genuine frame. */
bool wifi_bip_open(const uint8_t igtk[16], unsigned id, uint64_t *ipn, const uint8_t *frame,
                   unsigned size);
