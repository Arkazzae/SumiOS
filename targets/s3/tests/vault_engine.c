/* Host-only model of the three chip primitives. No secrets or real cards.
 * QEMU and the Cardputer use the register driver, never this test model. */
#include "../vault.h"
#include "../boot/loader/sha256.h"
#include <string.h>

#ifdef S3_VAULT_TEST
/* Simulate an idle engine with gated clocks, including mid-job failure. */
bool no_sha, no_aes;
#endif

static uint32_t rotate(uint32_t x, unsigned shift)
{
    return (x << shift) | (x >> (32 - shift));
}

static void sha1_block(uint32_t *h, const uint8_t *input)
{
    static const uint32_t k[] = {0x5a827999, 0x6ed9eba1, 0x8f1bbcdc, 0xca62c1d6};
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], w[80];
    for (unsigned i = 0; i < 80; ++i) {
        uint32_t f = i < 20 ? ((b & c) | (~b & d)) :
                     i >= 40 && i < 60 ? ((b & c) | (c & d) | (d & b)) : b ^ c ^ d;
        if (i < 16) {
            w[i] = (uint32_t)input[0] << 24 | (uint32_t)input[1] << 16 |
                   (uint32_t)input[2] << 8 | input[3];
            input += 4;
        } else {
            w[i] = rotate(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
        }
        uint32_t t = rotate(a, 5) + f + e + w[i] + k[i / 20];
        e = d;
        d = c;
        c = rotate(b, 30);
        b = a;
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

bool vault_sha(bool sha1, bool start, uint8_t digest[32], const uint8_t block[64])
{
    unsigned bytes = sha1 ? 20 : 32;
#ifdef S3_VAULT_TEST
    if (no_sha) {
        memset(digest, 0, bytes);
        return true;
    }
#endif
    s3_sha256_t h;
    s3_sha256_begin(&h);
    if (!start) {
        for (unsigned i = 0; i < bytes; ++i)
            h.state[i / 4] = h.state[i / 4] << 8 | digest[i];
    } else if (sha1) {
        static const uint32_t iv[] = {0x67452301,0xefcdab89,0x98badcfe,0x10325476,0xc3d2e1f0};
        memcpy(h.state, iv, sizeof iv);
    }
    if (sha1)
        sha1_block(h.state, block);
    else
        s3_sha256_add(&h, block, 64);
    for (unsigned i = 0; i < bytes; ++i)
        digest[i] = (uint8_t)(h.state[i / 4] >> (24 - 8 * (i % 4)));
    return true;
}

bool vault_round(const uint32_t prefixes[2][8], uint32_t u[8])
{
#ifdef S3_VAULT_TEST
    if (no_sha)
        return false;
#endif
    uint8_t block[64] = {[32] = 128, [62] = 3};
    for (unsigned h = 0; h < 2; ++h) {
        memcpy(block, u, 32);
        memcpy(u, prefixes[h], 32);
        if (!vault_sha(false, false, (uint8_t *)u, block))
            return false;
    }
    return true;
}

static uint8_t rounds[240], sbox[256];

void vault_acquire(void) {}
void vault_release(void) { vault_wipe(rounds, sizeof rounds); }

static uint8_t twice(uint8_t x)
{
    return (x << 1) ^ (x & 128 ? 0x1b : 0);
}

static uint8_t substitute(uint8_t x)
{
    /* Build the FIPS 197 S-box once by inversion in GF(256). */
    uint8_t r = 1;
    for (int i = 0; i < 254; ++i) {
        uint8_t v = 0;
        for (int j = 7; j >= 0; --j)
            v = twice(v) ^ ((x >> j & 1) ? r : 0);
        r = v;
    }
    unsigned p = r | ((unsigned)r << 8);
    return 0x63 ^ r ^ (p >> 7) ^ (p >> 6) ^ (p >> 5) ^ (p >> 4);
}

bool vault_aes_key(const uint8_t key[32])
{
    if (!sbox[0])
        for (unsigned i = 0; i < 256; ++i)
            sbox[i] = substitute(i);
    memcpy(rounds, key, 32);
    uint8_t rc = 1;
    for (unsigned i = 32; i < sizeof rounds; i += 4) {
        for (unsigned j = 0; j < 4; ++j) {
            uint8_t v = rounds[i - 4 + j];
            if (i % 32 == 0)
                v = sbox[rounds[i - 4 + (j + 1) % 4]] ^ (j == 0 ? rc : 0);
            else if (i % 32 == 16)
                v = sbox[v];
            rounds[i + j] = rounds[i - 32 + j] ^ v;
        }
        if (i % 32 == 0)
            rc = twice(rc);
    }
    return true;
}

bool vault_aes(const uint8_t input[16], uint8_t output[16])
{
#ifdef S3_VAULT_TEST
    if (no_aes) {
        memset(output, 0, 16);
        return true;
    }
#endif
    for (unsigned i = 0; i < 16; ++i)
        output[i] = input[i] ^ rounds[i];
    for (unsigned r = 1; r <= 14; ++r) {
        uint8_t t[16];
        for (unsigned i = 0; i < 16; ++i)
            t[i] = sbox[output[(i + 4 * (i % 4)) % 16]];
        for (unsigned i = 0; i < 16; ++i) {
            const uint8_t *p = t + (i & ~3u);
            uint8_t v = t[i];
            if (r != 14)
                v ^= p[0] ^ p[1] ^ p[2] ^ p[3] ^ twice(v ^ p[(i + 1) % 4]);
            output[i] = v ^ rounds[r * 16 + i];
        }
    }
    return true;
}
