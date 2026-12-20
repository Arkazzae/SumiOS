/* FIPS 186-5 section 6.4.2, NIST SP 800-186 section 3.2.1.3.
 * Variable time. All inputs are public. Never use for signing or key agreement. */
#include "p256.h"

typedef uint32_t number_t[8]; /* Little-endian limbs. */
typedef struct {
    number_t m, square; /* Modulus and (2^256)^2 mod m. */
    uint32_t factor;     /* -1 / m mod 2^32. */
} modulus_t;

static const modulus_t field = {
    {0xffffffff, 0xffffffff, 0xffffffff, 0x00000000,
      0x00000000, 0x00000000, 0x00000001, 0xffffffff},
    {0x00000003, 0x00000000, 0xffffffff, 0xfffffffb,
      0xfffffffe, 0xffffffff, 0xfffffffd, 0x00000004},
    0x00000001,
};
static const modulus_t order = {
    {0xfc632551, 0xf3b9cac2, 0xa7179e84, 0xbce6faad,
      0xffffffff, 0xffffffff, 0x00000000, 0xffffffff},
    {0xbe79eea2, 0x83244c95, 0x49bd6fa6, 0x4699799c,
      0x2b6bec59, 0x2845b239, 0xf3d95620, 0x66e12d94},
    0xee00bc4f,
};
static const number_t gx = {0xd898c296, 0xf4a13945, 0x2deb33a0, 0x77037d81,
      0x63a440f2, 0xf8bce6e5, 0xe12c4247, 0x6b17d1f2};
static const number_t gy = {0x37bf51f5, 0xcbb64068, 0x6b315ece, 0x2bce3357,
      0x7c0f9e16, 0x8ee7eb4a, 0xfe1a7f9b, 0x4fe342e2};
static const number_t b = {0x27d2604b, 0x3bce3c3e, 0xcc53b0f6, 0x651d06b0,
      0x769886bc, 0xb3ebbd55, 0xaa3a93e7, 0x5ac635d8};
static const number_t one = {1}, zero = {0};

static void decode(number_t out, const uint8_t *bytes)
{
    for (unsigned i = 0; i < 8; ++i, bytes += 4)
        out[7 - i] = (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
                     (uint32_t)bytes[2] << 8 | bytes[3];
}

static void copy(number_t out, const number_t x)
{
    for (unsigned i = 0; i < 8; ++i)
        out[i] = x[i];
}

static int compare(const number_t x, const number_t y)
{
    for (int i = 7; i >= 0; --i)
        if (x[i] != y[i])
            return x[i] < y[i] ? -1 : 1;
    return 0;
}

static unsigned sum(number_t out, const number_t x, const number_t y)
{
    uint64_t carry = 0;
    for (unsigned i = 0; i < 8; ++i) {
        carry += (uint64_t)x[i] + y[i];
        out[i] = (uint32_t)carry;
        carry >>= 32;
    }
    return (unsigned)carry;
}

static unsigned difference(number_t out, const number_t x, const number_t y)
{
    uint64_t borrow = 0;
    for (unsigned i = 0; i < 8; ++i) {
        uint64_t d = (uint64_t)x[i] - y[i] - borrow;
        out[i] = (uint32_t)d;
        borrow = d >> 63;
    }
    return (unsigned)borrow;
}

/* Montgomery product x*y/R mod m for x,y < m, R = 2^256. Accumulate the
 * 512-bit product, then cancel its low words with multiples of m. The
 * quotient by R is less than 2*m and may still carry a 257th bit. */
static void product(number_t out, const number_t x, const number_t y, const modulus_t *mod)
{
    uint32_t t[17] = {0};
    for (unsigned i = 0; i < 8; ++i) {
        uint64_t carry = 0;
        for (unsigned j = 0; j < 8; ++j) {
            carry += (uint64_t)x[i] * y[j] + t[i + j];
            t[i + j] = (uint32_t)carry;
            carry >>= 32;
        }
        t[i + 8] = (uint32_t)carry;
    }
    for (unsigned i = 0; i < 8; ++i) {
        uint32_t scale = t[i] * mod->factor;
        uint64_t carry = 0;
        for (unsigned j = 0; j < 8; ++j) {
            carry += (uint64_t)scale * mod->m[j] + t[i + j];
            t[i + j] = (uint32_t)carry;
            carry >>= 32;
        }
        for (unsigned j = i + 8; carry && j < 17; ++j) {
            carry += t[j];
            t[j] = (uint32_t)carry;
            carry >>= 32;
        }
    }
    if (t[16] || compare(t + 8, mod->m) >= 0)
        difference(out, t + 8, mod->m);
    else
        copy(out, t + 8);
}

static bool bit(const number_t x, unsigned index)
{
    return (x[index / 32] >> (index % 32)) & 1;
}

/* Fermat inverse of a nonzero residue, kept in Montgomery form. */
static void inverse(number_t out, const number_t x, const modulus_t *mod)
{
    number_t exponent;
    static const number_t two = {2};
    difference(exponent, mod->m, two);
    product(out, one, mod->square, mod);
    for (int i = 255; i >= 0; --i) {
        product(out, out, out, mod);
        if (bit(exponent, i))
            product(out, out, x, mod);
    }
}

static void add(number_t out, const number_t x, const number_t y)
{
    if (sum(out, x, y) || compare(out, field.m) >= 0)
        difference(out, out, field.m);
}

static void sub(number_t out, const number_t x, const number_t y)
{
    if (difference(out, x, y))
        sum(out, out, field.m);
}

static void mul(number_t out, const number_t x, const number_t y)
{
    product(out, x, y, &field);
}

typedef struct {
    number_t x, y, z; /* Jacobian coordinates, z == 0 denotes infinity. */
} point_t;

static void affine(point_t *out, const number_t x, const number_t y)
{
    mul(out->x, x, field.square);
    mul(out->y, y, field.square);
    mul(out->z, one, field.square);
}

/* P-256 has cofactor one. Reject any noncanonical, infinite or off-curve key. */
static bool on_curve(const point_t *q)
{
    number_t lhs, rhs, t;
    mul(lhs, q->y, q->y);
    mul(rhs, q->x, q->x);
    mul(rhs, rhs, q->x);
    add(t, q->x, q->x);
    add(t, t, q->x);
    sub(rhs, rhs, t);
    mul(t, b, field.square);
    add(rhs, rhs, t);
    return !compare(lhs, rhs);
}

static void twice(point_t *a)
{
    if (!compare(a->z, zero))
        return;
    /* S = 4 X Y², M = 3 (X - Z²)(X + Z²), Z' = 2 Y Z. */
    number_t s, m, yy, t, z2;
    mul(yy, a->y, a->y);
    mul(s, a->x, yy);
    add(s, s, s);
    add(s, s, s);
    mul(z2, a->z, a->z);
    sub(m, a->x, z2);
    add(t, a->x, z2);
    mul(m, m, t);
    add(t, m, m);
    add(m, m, t);
    mul(a->z, a->y, a->z);
    add(a->z, a->z, a->z);
    mul(a->x, m, m);
    sub(a->x, a->x, s);
    sub(a->x, a->x, s);
    sub(t, s, a->x);
    mul(a->y, m, t);
    mul(t, yy, yy);
    for (unsigned i = 0; i < 3; ++i)
        add(t, t, t);
    sub(a->y, a->y, t);
}

/* Mixed Jacobian / affine addition. q always has z = 1. */
static void plus(point_t *a, const point_t *q)
{
    if (!compare(a->z, zero)) {
        *a = *q;
        return;
    }
    number_t h, r, h2, h3, v;
    mul(h, a->z, a->z);
    mul(r, h, a->z);
    mul(h, h, q->x);
    sub(h, h, a->x);
    mul(r, r, q->y);
    sub(r, r, a->y);
    if (!compare(h, zero)) {
        if (!compare(r, zero))
            twice(a);
        else
            copy(a->z, zero);
        return;
    }
    mul(h2, h, h);
    mul(h3, h2, h);
    mul(v, a->x, h2);
    mul(a->z, a->z, h);
    mul(a->x, r, r);
    sub(a->x, a->x, h3);
    sub(a->x, a->x, v);
    sub(a->x, a->x, v);
    sub(v, v, a->x);
    mul(v, r, v);
    mul(a->y, a->y, h3);
    sub(a->y, v, a->y);
}

bool s3_verify_p256(const uint8_t public_key[65], const uint8_t digest[32],
                    const uint8_t signature[64])
{
    number_t x, y, r, s, e, w, u, v;
    decode(x, public_key + 1);
    decode(y, public_key + 33);
    decode(r, signature);
    decode(s, signature + 32);
    if (public_key[0] != 4 || compare(x, field.m) >= 0 || compare(y, field.m) >= 0 ||
        !compare(r, zero) || compare(r, order.m) >= 0 ||
        !compare(s, zero) || compare(s, order.m) >= 0)
        return false;
    point_t q, g, a = {0};
    affine(&q, x, y);
    if (!on_curve(&q))
        return false;
    affine(&g, gx, gy);
    decode(e, digest);
    if (compare(e, order.m) >= 0)
        difference(e, e, order.m);
    product(s, s, order.square, &order);
    inverse(w, s, &order);
    /* w is in Montgomery form. Ordinary e and r give ordinary scalars. */
    product(u, e, w, &order);
    product(v, r, w, &order);
    for (int i = 255; i >= 0; --i) {
        twice(&a);
        if (bit(u, i))
            plus(&a, &g);
        if (bit(v, i))
            plus(&a, &q);
    }
    if (!compare(a.z, zero))
        return false;
    inverse(w, a.z, &field);
    mul(w, w, w);
    mul(x, a.x, w);
    mul(x, x, one);
    if (compare(x, order.m) >= 0)
        difference(x, x, order.m);
    return !compare(x, r);
}
