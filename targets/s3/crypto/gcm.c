/* GCM-AE and GCM-AD, SP 800-38D section 7, on the AES counter hook. */
#include "gcm.h"
#include "aes.h"
#include "ghash.h"
#include <string.h>

static void wipe(void *p, size_t n)
{
    volatile uint8_t *bytes = p;
    while (n--)
        *bytes++ = 0;
}

static void absorb(uint32_t y[4], const uint32_t h[4], const uint8_t *p, size_t n)
{
    for (; n >= 16; p += 16, n -= 16)
        s3_ghash(y, h, p);
    if (n) {
        uint8_t tail[16] = {0};
        memcpy(tail, p, n);
        s3_ghash(y, h, tail);
    }
}

/* The tag over aad and ciphertext, before encryption with E(J0). */
static void tag_of(const s3_aes_t *aes, const uint8_t nonce[12], const uint8_t *aad, size_t aad_size,
                   const uint8_t *cipher, size_t size, uint8_t out[16])
{
    uint8_t block[16] = {0}, counter[16] = {0};
    uint32_t h[4], y[4] = {0};
    s3_aes_ctr(aes, counter, block, 16);
    for (unsigned i = 0; i < 4; ++i)
        h[i] = (uint32_t)block[4 * i] << 24 | (uint32_t)block[4 * i + 1] << 16 |
               (uint32_t)block[4 * i + 2] << 8 | block[4 * i + 3];
    absorb(y, h, aad, aad_size);
    absorb(y, h, cipher, size);
    uint64_t lengths[2] = {(uint64_t)aad_size * 8, (uint64_t)size * 8};
    for (unsigned i = 0; i < 16; ++i)
        block[i] = (uint8_t)(lengths[i / 8] >> (56 - 8 * (i % 8)));
    s3_ghash(y, h, block);
    for (unsigned i = 0; i < 16; ++i)
        out[i] = (uint8_t)(y[i / 4] >> (24 - 8 * (i % 4)));
    memcpy(counter, nonce, 12);
    counter[15] = 1;
    s3_aes_ctr(aes, counter, out, 16);
    wipe(h, sizeof h);
    wipe(y, sizeof y);
    wipe(block, sizeof block);
}

void s3_gcm_seal(const uint8_t *key, size_t key_size, const uint8_t nonce[12], const uint8_t *aad,
                 size_t aad_size, uint8_t *text, size_t size, uint8_t tag[16])
{
    s3_aes_t aes;
    uint8_t counter[16] = {0};
    s3_aes_init(&aes, key, key_size);
    memcpy(counter, nonce, 12);
    counter[15] = 2;
    s3_aes_ctr(&aes, counter, text, size);
    tag_of(&aes, nonce, aad, aad_size, text, size, tag);
    wipe(&aes, sizeof aes);
}

bool s3_gcm_open(const uint8_t *key, size_t key_size, const uint8_t nonce[12], const uint8_t *aad,
                 size_t aad_size, uint8_t *text, size_t size, const uint8_t tag[16])
{
    s3_aes_t aes;
    uint8_t counter[16] = {0}, expected[16];
    s3_aes_init(&aes, key, key_size);
    tag_of(&aes, nonce, aad, aad_size, text, size, expected);
    uint8_t diff = 0;
    for (unsigned i = 0; i < 16; ++i)
        diff |= expected[i] ^ tag[i];
    if (!diff) {
        memcpy(counter, nonce, 12);
        counter[15] = 2;
        s3_aes_ctr(&aes, counter, text, size);
    }
    wipe(&aes, sizeof aes);
    wipe(expected, sizeof expected);
    return !diff;
}
