/* ChaCha20-Poly1305, RFC 8439 section 2.8, and the AEAD dispatch.
 * TLS 1.3 authenticates the 5-byte record header, TLS 1.2 a 13-byte
 * pseudo-header. Authenticate the ciphertext before exposing plaintext. */
#include "crypto.h"
#include "../crypto/gcm.h"

static uint32_t load(const uint8_t *b)
{
    return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static void store(uint8_t *b, uint32_t w)
{
    for (unsigned i = 0; i < 4; ++i)
        b[i] = w >> (8 * i);
}

static uint32_t rotate(uint32_t x, unsigned shift)
{
    return (x << shift) | (x >> (32 - shift));
}

static void round4(uint32_t x[16], unsigned a, unsigned b, unsigned c, unsigned d)
{
    x[a] += x[b];
    x[d] = rotate(x[d] ^ x[a], 16);
    x[c] += x[d];
    x[b] = rotate(x[b] ^ x[c], 12);
    x[a] += x[b];
    x[d] = rotate(x[d] ^ x[a], 8);
    x[c] += x[d];
    x[b] = rotate(x[b] ^ x[c], 7);
}

static void block(const uint8_t *key, const uint8_t *nonce, unsigned counter, uint8_t out[64])
{
    uint32_t start[16] = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574}, x[16];
    for (unsigned i = 0; i < 8; ++i)
        start[i + 4] = load(key + i * 4);
    start[12] = counter;
    for (unsigned i = 0; i < 3; ++i)
        start[i + 13] = load(nonce + i * 4);
    memcpy(x, start, sizeof x);
    for (unsigned i = 0; i < 10; ++i) {
        for (unsigned j = 0; j < 4; ++j)
            round4(x, j, j + 4, j + 8, j + 12);
        for (unsigned j = 0; j < 4; ++j)
            round4(x, j, 4 + (j + 1) % 4, 8 + (j + 2) % 4, 12 + (j + 3) % 4);
    }
    for (unsigned i = 0; i < 16; ++i)
        store(out + i * 4, x[i] + start[i]);
    vault_wipe(start, sizeof start);
    vault_wipe(x, sizeof x);
}

static void stream(const uint8_t *key, const uint8_t *nonce, uint8_t *data, size_t size)
{
    uint8_t bytes[64];
    unsigned counter = 1;
    while (size) {
        block(key, nonce, counter++, bytes);
        for (unsigned i = 0; i < 64 && size; ++i, --size)
            *data++ ^= bytes[i];
    }
    vault_wipe(bytes, sizeof bytes);
}

enum { MASK = (1 << 26) - 1 };

static void decode(uint32_t x[5], const uint8_t bytes[16])
{
    for (unsigned i = 0; i < 4; ++i)
        x[i] = (load(bytes + 3 * i) >> (2 * i)) & MASK;
    x[4] = load(bytes + 12) >> 8;
}

typedef struct { uint32_t r[5], h[5]; } poly_t;

static void absorb(poly_t *p, const uint8_t bytes[16])
{
    uint32_t x[5];
    decode(x, bytes);
    x[4] |= 1u << 24;
    for (unsigned i = 0; i < 5; ++i)
        x[i] += p->h[i];
    uint64_t t[5] = {0};
    for (unsigned i = 0; i < 5; ++i)
        for (unsigned j = 0; j < 5; ++j)
            t[(i + j) % 5] += (uint64_t)x[i] * p->r[j] * (i + j < 5 ? 1 : 5);
    for (unsigned k = 0; k < 3; ++k) {
        uint64_t c = 0;
        for (unsigned i = 0; i < 5; ++i) {
            c += t[i];
            t[i] = c & MASK;
            c >>= 26;
        }
        t[0] += 5 * c;
    }
    for (unsigned i = 0; i < 5; ++i)
        p->h[i] = t[i];
}

static void absorb_padded(poly_t *p, const uint8_t *data, size_t size)
{
    while (size >= 16) {
        absorb(p, data);
        data += 16;
        size -= 16;
    }
    if (size) {
        uint8_t tail[16] = {0};
        memcpy(tail, data, size);
        absorb(p, tail);
    }
}

static void tag(const uint8_t *key, const uint8_t *nonce, const uint8_t *aad, size_t aad_size,
                const uint8_t *data, size_t size, uint8_t out[16])
{
    uint8_t secret[64], lengths[16] = {0};
    poly_t p = {0};
    block(key, nonce, 0, secret);
    for (unsigned i = 3; i < 16; i += 4)
        secret[i] &= 15;
    for (unsigned i = 4; i < 16; i += 4)
        secret[i] &= 252;
    decode(p.r, secret);
    absorb_padded(&p, aad, aad_size);
    absorb_padded(&p, data, size);
    store(lengths, aad_size);
    store(lengths + 8, size);
    absorb(&p, lengths);
    /* Conditional subtraction of 2^130 - 5, followed by s mod 2^128. */
    uint32_t c = 5, q[5];
    for (unsigned i = 0; i < 5; ++i) {
        c += p.h[i];
        q[i] = c & MASK;
        c >>= 26;
    }
    for (unsigned i = 0; i < 5; ++i)
        p.h[i] ^= (0u - c) & (q[i] ^ p.h[i]);
    uint64_t acc = 0;
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t w = (p.h[i] >> (6 * i)) | (p.h[i + 1] << (26 - 6 * i));
        acc += (uint64_t)w + load(secret + 16 + 4 * i);
        store(out + 4 * i, acc);
        acc >>= 32;
    }
    vault_wipe(q, sizeof q);
    vault_wipe(&p, sizeof p);
    vault_wipe(secret, sizeof secret);
}

void tls_chacha_seal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t aad_size,
                     uint8_t *text, size_t size, uint8_t auth[16])
{
    stream(key, nonce, text, size);
    tag(key, nonce, aad, aad_size, text, size, auth);
}

bool tls_chacha_open(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t aad_size,
                     uint8_t *text, size_t size, const uint8_t auth[16])
{
    uint8_t expected[16];
    tag(key, nonce, aad, aad_size, text, size, expected);
    bool ok = tls_equal(auth, expected, sizeof expected);
    vault_wipe(expected, sizeof expected);
    if (ok)
        stream(key, nonce, text, size);
    return ok;
}

void tls_seal(unsigned cipher, const uint8_t *key, const uint8_t nonce[12], const uint8_t *aad,
              size_t aad_size, uint8_t *text, size_t size, uint8_t auth[16])
{
    if (cipher == TLS_CHACHA)
        tls_chacha_seal(key, nonce, aad, aad_size, text, size, auth);
    else
        s3_gcm_seal(key, cipher == TLS_AES128 ? 16 : 32, nonce, aad, aad_size, text, size, auth);
}

bool tls_open(unsigned cipher, const uint8_t *key, const uint8_t nonce[12], const uint8_t *aad,
              size_t aad_size, uint8_t *text, size_t size, const uint8_t auth[16])
{
    if (cipher == TLS_CHACHA)
        return tls_chacha_open(key, nonce, aad, aad_size, text, size, auth);
    return s3_gcm_open(key, cipher == TLS_AES128 ? 16 : 32, nonce, aad, aad_size, text, size, auth);
}
