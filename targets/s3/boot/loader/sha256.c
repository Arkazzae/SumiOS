/* FIPS 180-4, section 6.2. One bounded buffer at a time, no heap or hardware engine. */
#include "image.h"
#include "sha256.h"
#include "screen.h"

static uint32_t rotate(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32 - n));
}

static void compress(uint32_t state[8], const uint8_t *block)
{
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    };
    uint32_t w[64];
    for (unsigned i = 0; i < 16; ++i, block += 4)
        w[i] = (uint32_t)block[0] << 24 | (uint32_t)block[1] << 16 |
               (uint32_t)block[2] << 8 | block[3];
    for (unsigned i = 16; i < 64; ++i) {
        uint32_t x = w[i - 15], y = w[i - 2];
        uint32_t s0 = rotate(x, 7) ^ rotate(x, 18) ^ (x >> 3);
        uint32_t s1 = rotate(y, 17) ^ rotate(y, 19) ^ (y >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (unsigned i = 0; i < 64; ++i) {
        uint32_t s1 = rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25);
        uint32_t s0 = rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22);
        uint32_t t = h + s1 + ((e & f) ^ (~e & g)) + k[i] + w[i];
        uint32_t u = s0 + ((a & b) ^ (b & c) ^ (a & c));
        h = g;
        g = f;
        f = e;
        e = d + t;
        d = c;
        c = b;
        b = a;
        a = t + u;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

void s3_sha256_begin(s3_sha256_t *hash)
{
    uint32_t *state = hash->state;
    state[0] = 0x6a09e667;
    state[1] = 0xbb67ae85;
    state[2] = 0x3c6ef372;
    state[3] = 0xa54ff53a;
    state[4] = 0x510e527f;
    state[5] = 0x9b05688c;
    state[6] = 0x1f83d9ab;
    state[7] = 0x5be0cd19;
    hash->bytes = 0;
}

void s3_sha256_add(s3_sha256_t *hash, const void *input, size_t size)
{
    const uint8_t *p = input;
    unsigned used = hash->bytes % 64;
    hash->bytes += size;
    while (size) {
        if (!used && size >= 64) {
            compress(hash->state, p);
            p += 64;
            size -= 64;
        } else {
            hash->block[used++] = *p++;
            --size;
            if (used == 64) {
                compress(hash->state, hash->block);
                used = 0;
            }
        }
    }
}

static void finish(s3_sha256_t *hash)
{
    uint64_t bits = hash->bytes * 8;
    unsigned at = hash->bytes % 64;
    hash->block[at++] = 0x80;
    if (at > 56) {
        while (at < 64)
            hash->block[at++] = 0;
        compress(hash->state, hash->block);
        at = 0;
    }
    while (at < 56)
        hash->block[at++] = 0;
    for (unsigned i = 0; i < 8; ++i)
        hash->block[63 - i] = (uint8_t)(bits >> (8 * i));
    compress(hash->state, hash->block);
}

void s3_sha256_end(s3_sha256_t *hash, uint8_t digest[32])
{
    finish(hash);
    for (unsigned i = 0; i < 32; ++i)
        digest[i] = (uint8_t)(hash->state[i / 4] >> (24 - 8 * (i % 4)));
}

bool sha256_matches(const uint8_t *input, uint32_t size, const uint32_t expected[8])
{
    if (size > MAPPED_LIMIT)
        return false;
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
#ifdef S3_BOOT_SCREEN
    /* Only the mapped payload can exceed the resident image limit. A
     * signed slot has already passed a separate read of the entire file. */
    unsigned start = loader_screen_percent();
    for (uint32_t pos = 0; pos < size;) {
        unsigned n = size - pos;
        if (n > 16384)
            n = 16384;
        s3_sha256_add(&hash, input + pos, n);
        pos += n;
        if (size > IMAGE_LIMIT && start < S3_BOOT_MAPPED)
            loader_screen_set(start + (S3_BOOT_MAPPED - start) * pos / size);
    }
#else
    s3_sha256_add(&hash, input, size);
#endif
    finish(&hash);
    for (unsigned i = 0; i < 8; ++i)
        if (hash.state[i] != expected[i])
            return false;
    return true;
}
