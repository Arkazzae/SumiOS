/* Constant-time AES without tables. Two blocks are processed together as
 * eight 32-bit slices: bit b of byte i of block k sits in slice b at
 * position 16k + i. The S-box is the inverse in GF(2^8), computed as
 * x^254 with four multiplications and seven squarings, followed by the
 * affine map of FIPS 197 section 5.1.1. */
#include "aes.h"
#include <string.h>

typedef uint32_t slices_t[8];

static void wipe(void *p, size_t n)
{
    volatile uint8_t *bytes = p;
    while (n--)
        *bytes++ = 0;
}

/* Reduce a product of degree 14 by x^8 = x^4 + x^3 + x + 1. */
static void reduce(slices_t r, uint32_t t[15])
{
    for (unsigned k = 14; k >= 8; --k) {
        t[k - 4] ^= t[k];
        t[k - 5] ^= t[k];
        t[k - 7] ^= t[k];
        t[k - 8] ^= t[k];
    }
    memcpy(r, t, sizeof(slices_t));
}

static void multiply(slices_t r, const slices_t a, const slices_t b)
{
    uint32_t t[15] = {0};
    for (unsigned i = 0; i < 8; ++i)
        for (unsigned j = 0; j < 8; ++j)
            t[i + j] ^= a[i] & b[j];
    reduce(r, t);
}

static void square(slices_t r, const slices_t a)
{
    uint32_t t[15] = {0};
    for (unsigned i = 0; i < 8; ++i)
        t[2 * i] = a[i];
    reduce(r, t);
}

static void substitute(slices_t s)
{
    slices_t x2, x3, x12, t;
    square(x2, s);
    multiply(x3, x2, s);
    square(t, x3);
    square(x12, t);
    multiply(t, x12, x3);     /* x^15 */
    for (unsigned i = 0; i < 4; ++i)
        square(t, t);         /* x^240 */
    multiply(t, t, x12);      /* x^252 */
    multiply(t, t, x2);       /* x^254 */
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t v = t[i] ^ t[(i + 4) & 7] ^ t[(i + 5) & 7] ^ t[(i + 6) & 7] ^ t[(i + 7) & 7];
        s[i] = (0x63 >> i) & 1 ? ~v : v;
    }
}

/* Row r of each column moves left by r columns, in both blocks. */
static uint32_t shift_rows(uint32_t w)
{
    uint32_t out = w & 0x11111111;
    for (unsigned r = 1; r < 4; ++r) {
        uint32_t x = w & (0x11111111u << r), s = 4 * r;
        uint32_t low = (0xffffu >> s) * 0x10001u, high = ((0xffffu << (16 - s)) & 0xffff) * 0x10001u;
        out |= ((x >> s) & low) | ((x << (16 - s)) & high);
    }
    return out;
}

/* Row r takes the byte of row r + k in the same column. */
static uint32_t rotate(uint32_t w, unsigned k)
{
    static const uint32_t keep[4] = {0, 0x77777777, 0x33333333, 0x11111111};
    return ((w >> k) & keep[k]) | ((w << (4 - k)) & ~keep[k]);
}

static void mix_columns(slices_t s)
{
    slices_t t, others;
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t one = rotate(s[i], 1);
        t[i] = s[i] ^ one;
        others[i] = one ^ rotate(s[i], 2) ^ rotate(s[i], 3);
    }
    /* Double t: x times the polynomial, folding x^8 into 0x1b. */
    s[0] = t[7] ^ others[0];
    s[1] = t[0] ^ t[7] ^ others[1];
    s[2] = t[1] ^ others[2];
    s[3] = t[2] ^ t[7] ^ others[3];
    s[4] = t[3] ^ t[7] ^ others[4];
    s[5] = t[4] ^ others[5];
    s[6] = t[5] ^ others[6];
    s[7] = t[6] ^ others[7];
}

static void slice(slices_t s, const uint8_t *bytes, unsigned count)
{
    memset(s, 0, sizeof(slices_t));
    for (unsigned i = 0; i < count; ++i)
        for (unsigned b = 0; b < 8; ++b)
            s[b] |= (uint32_t)((bytes[i] >> b) & 1) << i;
}

static void unslice(uint8_t *bytes, const slices_t s, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) {
        unsigned v = 0;
        for (unsigned b = 0; b < 8; ++b)
            v |= ((s[b] >> i) & 1) << b;
        bytes[i] = (uint8_t)v;
    }
}

void s3_aes_init(s3_aes_t *a, const uint8_t *key, size_t size)
{
    unsigned nk = size / 4, rounds = nk + 6, total = 4 * (rounds + 1);
    uint8_t w[240], rcon = 1;
    memcpy(w, key, size);
    for (unsigned i = nk; i < total; ++i) {
        uint8_t t[4];
        memcpy(t, w + 4 * (i - 1), 4);
        if (i % nk == 0 || (nk == 8 && i % nk == 4)) {
            if (i % nk == 0) {
                uint8_t first = t[0];
                t[0] = t[1];
                t[1] = t[2];
                t[2] = t[3];
                t[3] = first;
            }
            slices_t s;
            slice(s, t, 4);
            substitute(s);
            unslice(t, s, 4);
            wipe(s, sizeof s);
            if (i % nk == 0) {
                t[0] ^= rcon;
                rcon = (uint8_t)(rcon << 1 ^ (rcon >> 7) * 0x1b);
            }
        }
        for (unsigned j = 0; j < 4; ++j)
            w[4 * i + j] = w[4 * (i - nk) + j] ^ t[j];
    }
    a->rounds = rounds;
    for (unsigned r = 0; r <= rounds; ++r) {
        uint8_t both[32];
        memcpy(both, w + 16 * r, 16);
        memcpy(both + 16, w + 16 * r, 16);
        slice(a->keys[r], both, 32);
        wipe(both, sizeof both);
    }
    wipe(w, sizeof w);
}

static void encrypt(const s3_aes_t *a, slices_t s)
{
    for (unsigned i = 0; i < 8; ++i)
        s[i] ^= a->keys[0][i];
    for (unsigned r = 1; r <= a->rounds; ++r) {
        substitute(s);
        for (unsigned i = 0; i < 8; ++i)
            s[i] = shift_rows(s[i]);
        if (r != a->rounds)
            mix_columns(s);
        for (unsigned i = 0; i < 8; ++i)
            s[i] ^= a->keys[r][i];
    }
}

static void next(uint8_t counter[16])
{
    for (unsigned i = 15; i >= 12; --i)
        if (++counter[i])
            break;
}

void s3_aes_ctr(const s3_aes_t *a, uint8_t counter[16], uint8_t *data, size_t size)
{
    uint8_t blocks[32];
    slices_t s;
    while (size) {
        memcpy(blocks, counter, 16);
        next(counter);
        memcpy(blocks + 16, counter, 16);
        slice(s, blocks, 32);
        encrypt(a, s);
        unslice(blocks, s, 32);
        size_t take = size < 32 ? size : 32;
        if (take > 16)
            next(counter);
        for (size_t i = 0; i < take; ++i)
            data[i] ^= blocks[i];
        data += take;
        size -= take;
    }
    wipe(blocks, sizeof blocks);
    wipe(s, sizeof s);
}
