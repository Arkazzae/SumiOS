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

/* top is 2^128 within the block, as limb 4 holds it: set for every whole
 * block, clear for a raw Poly1305 tail that carries its own 1 byte. */
static void absorb_block(poly_t *p, const uint8_t bytes[16], uint32_t top)
{
    uint32_t x[5];
    decode(x, bytes);
    x[4] |= top;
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

static void absorb(poly_t *p, const uint8_t bytes[16])
{
    absorb_block(p, bytes, 1u << 24);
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

/* Conditional subtraction of 2^130 - 5, followed by s mod 2^128. */
static void finish(poly_t *p, const uint8_t s[16], uint8_t out[16])
{
    uint32_t c = 5, q[5];
    for (unsigned i = 0; i < 5; ++i) {
        c += p->h[i];
        q[i] = c & MASK;
        c >>= 26;
    }
    for (unsigned i = 0; i < 5; ++i)
        p->h[i] ^= (0u - c) & (q[i] ^ p->h[i]);
    uint64_t acc = 0;
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t w = (p->h[i] >> (6 * i)) | (p->h[i + 1] << (26 - 6 * i));
        acc += (uint64_t)w + load(s + 4 * i);
        store(out + 4 * i, acc);
        acc >>= 32;
    }
    vault_wipe(q, sizeof q);
    vault_wipe(p, sizeof *p);
}

static void clamp(uint8_t r[16])
{
    for (unsigned i = 3; i < 16; i += 4)
        r[i] &= 15;
    for (unsigned i = 4; i < 16; i += 4)
        r[i] &= 252;
}

static void tag(const uint8_t *key, const uint8_t *nonce, const uint8_t *aad, size_t aad_size,
                const uint8_t *data, size_t size, uint8_t out[16])
{
    uint8_t secret[64], lengths[16] = {0};
    poly_t p = {0};
    block(key, nonce, 0, secret);
    clamp(secret);
    decode(p.r, secret);
    absorb_padded(&p, aad, aad_size);
    absorb_padded(&p, data, size);
    store(lengths, aad_size);
    store(lengths + 8, size);
    absorb(&p, lengths);
    finish(&p, secret + 16, out);
    vault_wipe(secret, sizeof secret);
}

/* The pieces OpenSSH's chacha20-poly1305 builds on: one block, the stream
 * from block 1, and Poly1305 of RFC 8439 section 2.5 over any length. */
void tls_chacha_block(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t out[64])
{
    block(key, nonce, counter, out);
}

void tls_chacha_xor(const uint8_t key[32], const uint8_t nonce[12], uint8_t *data, size_t size)
{
    stream(key, nonce, data, size);
}

void tls_poly1305(const uint8_t key[32], const uint8_t *data, size_t size, uint8_t out[16])
{
    uint8_t r[16], tail[16] = {0};
    poly_t p = {0};
    memcpy(r, key, 16);
    clamp(r);
    decode(p.r, r);
    for (; size >= 16; data += 16, size -= 16)
        absorb(&p, data);
    if (size) {
        memcpy(tail, data, size);
        tail[size] = 1;
        absorb_block(&p, tail, 0);
    }
    finish(&p, key + 16, out);
    vault_wipe(r, sizeof r);
    vault_wipe(tail, sizeof tail);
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

/* Records. TLS 1.3 XORs the sequence into the IV and hides the content
 * type inside; TLS 1.2 AES-GCM sends 8 explicit nonce bytes after a 4-byte
 * implicit part and authenticates a 13-byte pseudo-header. */
static void record_nonce(unsigned version, unsigned cipher, const tls_traffic_t *k, uint8_t out[12])
{
    memcpy(out, k->iv, 12);
    for (unsigned i = 0; i < 8; ++i) {
        uint8_t b = (uint8_t)(k->sequence >> (8 * i));
        if (version == 12 && cipher != TLS_CHACHA)
            out[11 - i] = b;
        else
            out[11 - i] ^= b;
    }
}

static void pseudo_header(const tls_traffic_t *k, unsigned type, unsigned size, uint8_t aad[13])
{
    for (unsigned i = 0; i < 8; ++i)
        aad[i] = (uint8_t)(k->sequence >> (56 - 8 * i));
    aad[8] = (uint8_t)type;
    aad[9] = 3;
    aad[10] = 3;
    aad[11] = (uint8_t)(size >> 8);
    aad[12] = (uint8_t)size;
}

size_t tls_record_seal(unsigned version, unsigned cipher, tls_traffic_t *k, unsigned type, const uint8_t *data,
                       size_t n, uint8_t *out)
{
    uint8_t iv[12], aad[13];
    if (k->sequence == UINT64_MAX)
        return 0;
    record_nonce(version, cipher, k, iv);
    out[1] = 3;
    out[2] = 3;
    uint8_t *text;
    size_t size, explicit = 0;
    if (version == 13) {
        out[0] = 23;
        text = out + 5;
        if (n)
            memmove(text, data, n);
        text[n] = (uint8_t)type;
        size = n + 1;
        out[3] = (uint8_t)((size + 16) >> 8);
        out[4] = (uint8_t)(size + 16);
        memcpy(aad, out, 5);
        tls_seal(cipher, k->key, iv, aad, 5, text, size, text + size);
    } else {
        explicit = cipher == TLS_CHACHA ? 0 : 8;
        out[0] = (uint8_t)type;
        memcpy(out + 5, iv + 4, explicit);
        text = out + 5 + explicit;
        if (n)
            memmove(text, data, n);
        size = n;
        out[3] = (uint8_t)((explicit + size + 16) >> 8);
        out[4] = (uint8_t)(explicit + size + 16);
        pseudo_header(k, type, (unsigned)size, aad);
        tls_seal(cipher, k->key, iv, aad, 13, text, size, text + size);
    }
    ++k->sequence;
    return 5 + explicit + size + 16;
}

bool tls_record_open(unsigned version, unsigned cipher, tls_traffic_t *k, const uint8_t header[5], uint8_t *body,
                     unsigned *type, unsigned *size)
{
    uint8_t iv[12], aad[13];
    unsigned n = *size;
    if (k->sequence == UINT64_MAX)
        return false;
    record_nonce(version, cipher, k, iv);
    if (version == 13) {
        if (*type != 23 || n < 17)
            return false;
        memcpy(aad, header, 5);
        n -= 16; /* TLSInnerPlaintext, padding included, at most 2^14 + 1 bytes */
        if (n > 16385 || !tls_open(cipher, k->key, iv, aad, 5, body, n, body + n))
            return false;
        while (n && !body[n - 1])
            --n;
        if (!n)
            return false;
        *type = body[--n];
    } else {
        unsigned explicit = cipher == TLS_CHACHA ? 0 : 8;
        if (n < explicit + 16)
            return false;
        memcpy(iv + 4, body, explicit);
        n -= explicit + 16;
        pseudo_header(k, *type, n, aad);
        if (!tls_open(cipher, k->key, iv, aad, 13, body + explicit, n, body + explicit + n))
            return false;
        if (n)
            memmove(body, body + explicit, n);
    }
    ++k->sequence;
    *size = n;
    return true;
}

void tls_traffic13(unsigned hash, unsigned cipher, tls_traffic_t *k, const uint8_t *secret)
{
    tls_expand_label(hash, secret, "key", NULL, 0, k->key, cipher == TLS_AES128 ? 16 : 32);
    tls_expand_label(hash, secret, "iv", NULL, 0, k->iv, 12);
    k->sequence = 0;
}
