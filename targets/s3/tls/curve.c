/* X25519, RFC 7748 section 5. Each field element uses 17 limbs of
 * 15 bits. Multiplication folds the upper half with 2^255 = 19. Every sum
 * fits 32 bits: this chip has no carry, so the compiler makes a branch of
 * the one in a 64-bit sum, and the time would depend on the values. */
#include "crypto.h"

enum { MASK = 32767 };

static void carry(fe_t out, uint32_t t[17])
{
    /* After the first pass only limb zero can exceed the mask. The
     * second can wrap once. The last pass absorbs that possible 19. */
    for (unsigned pass = 0; pass < 3; ++pass) {
        uint32_t c = 0;
        for (unsigned i = 0; i < 17; ++i) {
            c += t[i];
            t[i] = c & MASK;
            c >>= 15;
        }
        t[0] += 19 * c;
    }
    for (unsigned i = 0; i < 17; ++i)
        out[i] = (uint16_t)t[i];
}

static void sum(fe_t r, const fe_t a, const fe_t b)
{
    uint32_t t[17];
    for (unsigned i = 0; i < 17; ++i)
        t[i] = (uint32_t)a[i] + b[i];
    carry(r, t);
}

static void difference(fe_t r, const fe_t a, const fe_t b)
{
    uint32_t t[17];
    for (unsigned i = 0; i < 17; ++i)
        t[i] = (uint32_t)a[i] + 2 * MASK - b[i];
    t[0] -= 36; /* Add twice the field modulus before subtraction. */
    carry(r, t);
}

static void multiply(fe_t r, const fe_t a, const fe_t b)
{
    uint32_t t[34] = {0};
    /* A limb, a product of two and a carry are below 2^30 + 2^16. */
    for (unsigned i = 0; i < 17; ++i) {
        uint32_t c = 0;
        for (unsigned j = 0; j < 17; ++j) {
            c += t[i + j] + (uint32_t)a[i] * b[j];
            t[i + j] = c & MASK;
            c >>= 15;
        }
        t[i + 17] = c;
    }
    for (unsigned i = 0; i < 17; ++i)
        t[i] += 19 * t[i + 17];
    carry(r, t);
}

static void swap(fe_t a, fe_t b, unsigned flag)
{
    uint16_t mask = (uint16_t)(0u - flag);
    for (unsigned i = 0; i < 17; ++i) {
        uint16_t d = mask & (a[i] ^ b[i]);
        a[i] ^= d;
        b[i] ^= d;
    }
}

void tls_fe_add(fe_t r, const fe_t a, const fe_t b)
{
    sum(r, a, b);
}

void tls_fe_sub(fe_t r, const fe_t a, const fe_t b)
{
    difference(r, a, b);
}

void tls_fe_mul(fe_t r, const fe_t a, const fe_t b)
{
    multiply(r, a, b);
}

void tls_x_start(tls_ladder_t *j, const uint8_t key[32], const uint8_t point[32])
{
    memset(j, 0, sizeof *j);
    memcpy(j->scalar, key, 32);
    j->scalar[0] &= 248;
    j->scalar[31] = (j->scalar[31] & 127) | 64;
    for (unsigned i = 0; i < 255; ++i)
        j->x[i / 15] |= ((point[i / 8] >> (i % 8)) & 1) << (i % 15);
    j->u[0] = j->z[0] = j->inverse[0] = 1;
    memcpy(j->w, j->x, sizeof j->w);
}

static void ladder(tls_ladder_t *j, unsigned bit)
{
    static const fe_t a24 = {121665 & MASK, 121665 >> 15};
    fe_t a, aa, b, bb, e, c, d, da, cb;
    unsigned k = (j->scalar[bit / 8] >> (bit % 8)) & 1;
    swap(j->u, j->w, k);
    swap(j->v, j->z, k);
    sum(a, j->u, j->v);
    multiply(aa, a, a);
    difference(b, j->u, j->v);
    multiply(bb, b, b);
    difference(e, aa, bb);
    sum(c, j->w, j->z);
    difference(d, j->w, j->z);
    multiply(da, d, a);
    multiply(cb, c, b);
    sum(c, da, cb);
    multiply(j->w, c, c);
    difference(d, da, cb);
    multiply(d, d, d);
    multiply(j->z, j->x, d);
    multiply(j->u, aa, bb);
    multiply(c, a24, e);
    sum(c, c, aa);
    multiply(j->v, e, c);
    swap(j->u, j->w, k);
    swap(j->v, j->z, k);
}

bool tls_x_step(tls_ladder_t *j, unsigned budget)
{
    while (budget-- && j->bit < 510) {
        if (j->bit < 255) {
            ladder(j, 254 - j->bit);
        } else {
            /* Invert v with the fixed exponent 2^255 - 21. */
            unsigned bit = 509 - j->bit;
            multiply(j->inverse, j->inverse, j->inverse);
            if (bit != 4 && bit != 2)
                multiply(j->inverse, j->inverse, j->v);
        }
        ++j->bit;
    }
    return j->bit == 510;
}

bool tls_x_finish(tls_ladder_t *j, uint8_t out[32])
{
    if (j->bit != 510)
        return false;
    multiply(j->x, j->u, j->inverse);
    unsigned c = 19;
    for (unsigned i = 0; i < 17; ++i) {
        c += j->x[i];
        j->u[i] = c & MASK;
        c >>= 15;
    }
    swap(j->x, j->u, c);
    memset(out, 0, 32);
    for (unsigned i = 0; i < 255; ++i)
        out[i / 8] |= ((j->x[i / 15] >> (i % 15)) & 1) << (i % 8);
    vault_wipe(j, sizeof *j);
    return !tls_equal(out, (const uint8_t[32]){0}, 32);
}
