/* BLAKE2s from RFC 7693, section 3, with the parameter block reduced to
 * the digest and key lengths (no salt, personalisation or tree mode). */
#include "blake2s.h"
#include <stdbool.h>
#include <string.h>

static const uint32_t iv[8] = {
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
};

static const uint8_t sigma[10][16] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
    {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
    {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
    {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
    {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
};

void wg_wipe(void *p, size_t size)
{
    volatile uint8_t *v = p;
    while (size--)
        *v++ = 0;
}

static uint32_t load(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t rotr(uint32_t x, unsigned n)
{
    return x >> n | x << (32 - n);
}

#define G(a, b, c, d, x, y)                                                                        \
    do {                                                                                           \
        v[a] += v[b] + (x);                                                                        \
        v[d] = rotr(v[d] ^ v[a], 16);                                                              \
        v[c] += v[d];                                                                              \
        v[b] = rotr(v[b] ^ v[c], 12);                                                              \
        v[a] += v[b] + (y);                                                                        \
        v[d] = rotr(v[d] ^ v[a], 8);                                                               \
        v[c] += v[d];                                                                              \
        v[b] = rotr(v[b] ^ v[c], 7);                                                               \
    } while (0)

static void compress(blake2s_t *b, const uint8_t block[BLAKE2S_BLOCK], bool last)
{
    uint32_t m[16], v[16];
    for (unsigned i = 0; i < 16; ++i)
        m[i] = load(block + 4 * i);
    for (unsigned i = 0; i < 8; ++i) {
        v[i] = b->h[i];
        v[i + 8] = iv[i];
    }
    v[12] ^= b->t[0];
    v[13] ^= b->t[1];
    if (last)
        v[14] = ~v[14];
    for (unsigned r = 0; r < 10; ++r) {
        const uint8_t *s = sigma[r];
        G(0, 4, 8, 12, m[s[0]], m[s[1]]);
        G(1, 5, 9, 13, m[s[2]], m[s[3]]);
        G(2, 6, 10, 14, m[s[4]], m[s[5]]);
        G(3, 7, 11, 15, m[s[6]], m[s[7]]);
        G(0, 5, 10, 15, m[s[8]], m[s[9]]);
        G(1, 6, 11, 12, m[s[10]], m[s[11]]);
        G(2, 7, 8, 13, m[s[12]], m[s[13]]);
        G(3, 4, 9, 14, m[s[14]], m[s[15]]);
    }
    for (unsigned i = 0; i < 8; ++i)
        b->h[i] ^= v[i] ^ v[i + 8];
    wg_wipe(m, sizeof m);
    wg_wipe(v, sizeof v);
}

static void count(blake2s_t *b, uint32_t n)
{
    b->t[0] += n;
    if (b->t[0] < n)
        ++b->t[1];
}

void blake2s_begin(blake2s_t *b, size_t out, const uint8_t *key, size_t key_size)
{
    memset(b, 0, sizeof *b);
    memcpy(b->h, iv, sizeof b->h);
    b->h[0] ^= 0x01010000u ^ (uint32_t)key_size << 8 ^ (uint32_t)out;
    b->out = (uint8_t)out;
    if (key_size) {
        memcpy(b->buffer, key, key_size);
        b->used = BLAKE2S_BLOCK;
    }
}

void blake2s_add(blake2s_t *b, const void *data, size_t size)
{
    const uint8_t *p = data;
    while (size) {
        /* The last block is compressed only in blake2s_end. */
        if (b->used == BLAKE2S_BLOCK) {
            count(b, BLAKE2S_BLOCK);
            compress(b, b->buffer, false);
            b->used = 0;
        }
        size_t n = BLAKE2S_BLOCK - b->used;
        if (n > size)
            n = size;
        memcpy(b->buffer + b->used, p, n);
        b->used += (uint8_t)n;
        p += n;
        size -= n;
    }
}

void blake2s_end(blake2s_t *b, uint8_t *out)
{
    count(b, b->used);
    memset(b->buffer + b->used, 0, BLAKE2S_BLOCK - b->used);
    compress(b, b->buffer, true);
    uint8_t full[32];
    for (unsigned i = 0; i < 8; ++i) {
        full[4 * i] = (uint8_t)b->h[i];
        full[4 * i + 1] = (uint8_t)(b->h[i] >> 8);
        full[4 * i + 2] = (uint8_t)(b->h[i] >> 16);
        full[4 * i + 3] = (uint8_t)(b->h[i] >> 24);
    }
    memcpy(out, full, b->out);
    wg_wipe(full, sizeof full);
    wg_wipe(b, sizeof *b);
}

void blake2s_hash2(uint8_t out[32], const void *a, size_t a_size, const void *b, size_t b_size)
{
    blake2s_t h;
    blake2s_begin(&h, 32, NULL, 0);
    blake2s_add(&h, a, a_size);
    if (b_size)
        blake2s_add(&h, b, b_size);
    blake2s_end(&h, out);
}

void blake2s_mac(uint8_t out[16], const uint8_t *key, size_t key_size, const void *data, size_t size)
{
    blake2s_t h;
    blake2s_begin(&h, 16, key, key_size);
    blake2s_add(&h, data, size);
    blake2s_end(&h, out);
}

void blake2s_hmac(uint8_t out[32], const uint8_t *key, size_t key_size, const void *data, size_t size)
{
    uint8_t pad[BLAKE2S_BLOCK] = {0}, inner[32];
    if (key_size > BLAKE2S_BLOCK)
        blake2s_hash2(pad, key, key_size, NULL, 0);
    else if (key_size)
        memcpy(pad, key, key_size);
    for (unsigned i = 0; i < sizeof pad; ++i)
        pad[i] ^= 0x36;
    blake2s_t h;
    blake2s_begin(&h, 32, NULL, 0);
    blake2s_add(&h, pad, sizeof pad);
    blake2s_add(&h, data, size);
    blake2s_end(&h, inner);
    for (unsigned i = 0; i < sizeof pad; ++i)
        pad[i] ^= 0x36 ^ 0x5c;
    blake2s_begin(&h, 32, NULL, 0);
    blake2s_add(&h, pad, sizeof pad);
    blake2s_add(&h, inner, sizeof inner);
    blake2s_end(&h, out);
    wg_wipe(pad, sizeof pad);
    wg_wipe(inner, sizeof inner);
}

void blake2s_kdf(const uint8_t key[32], const void *input, size_t size, uint8_t *t1, uint8_t *t2,
                 uint8_t *t3)
{
    uint8_t prk[32], t[33];
    blake2s_hmac(prk, key, 32, input, size);
    t[0] = 1;
    blake2s_hmac(t, prk, 32, t, 1);
    if (t1)
        memcpy(t1, t, 32);
    if (t2 || t3) {
        t[32] = 2;
        blake2s_hmac(t, prk, 32, t, 33);
        if (t2)
            memcpy(t2, t, 32);
    }
    if (t3) {
        t[32] = 3;
        blake2s_hmac(t, prk, 32, t, 33);
        memcpy(t3, t, 32);
    }
    wg_wipe(prk, sizeof prk);
    wg_wipe(t, sizeof t);
}
