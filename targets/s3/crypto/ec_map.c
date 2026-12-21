/* P-256 has p = 3 mod 4, so a^((p + 1) / 4) is a square root of a if a has
 * one, and its square tells whether it is. One power with a public
 * exponent is both the test and the root. */
#include "ec_map.h"
#include "bn.h"
#include "ec_curve.h"

enum { N = EC_MAP_WORDS, BITS = 32 * N, INVERT = 1, FIRST, SECOND, LIFT, DONE };
typedef uint32_t fe_t[N];

/* p - 2 and (p + 1) / 4. */
static const uint32_t inverse[N] = {
    0xfffffffd, 0xffffffff, 0xffffffff, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0xffffffff};
static const uint32_t root[N] = {
    0x00000000, 0x00000000, 0x40000000, 0x00000000, 0x00000000, 0x40000000, 0xc0000000, 0x3fffffff};
/* b / 3 and b / 30, that is -b / a and b / (Z a), in the Montgomery domain. */
static const uint32_t third[N] = {
    0x6341949f, 0x9d899fcb, 0x7d816585, 0x8efaac9a, 0xa7b5ba47, 0xa1e0b58e, 0x01826d67, 0xf4100209};
static const uint32_t thirtieth[N] = {
    0xf0535ba9, 0x5c8dc32d, 0x8c8cf08d, 0xc17f77a9, 0x43f892a0, 0x7696788e, 0x99c03e24, 0x98680033};
static const uint32_t zero[N];

static void wipe(void *p, size_t n)
{
    volatile uint8_t *bytes = p;
    while (n--)
        *bytes++ = 0;
}

static void mul(uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    bn_mont(r, a, b, ec_p256.p, ec_p256.factor_p, N);
}

static void add(uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    bn_add_mod(r, a, b, ec_p256.p, N);
}

static void sub(uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    bn_sub_mod(r, a, b, ec_p256.p, N);
}

static void copy(uint32_t *r, const uint32_t *a)
{
    for (unsigned i = 0; i < N; ++i)
        r[i] = a[i];
}

/* A value below 2^256 has at most one modulus m > 2^255 to take away.
 * Returns all ones if it was below m. */
static uint32_t reduce(uint32_t *x, const uint32_t *m)
{
    fe_t d;
    uint32_t below = 0u - bn_sub(d, x, m, N);
    bn_select(x, x, d, below, N);
    wipe(d, sizeof d);
    return below;
}

/* r = x^3 - 3x + b */
static void curve(uint32_t *r, const uint32_t *x)
{
    fe_t t;
    mul(t, x, x);
    mul(t, t, x);
    sub(t, t, x);
    sub(t, t, x);
    sub(t, t, x);
    add(r, t, ec_p256.b);
    wipe(t, sizeof t);
}

static void power(ec_map_t *j, const uint32_t *exponent, const uint32_t *base)
{
    j->exponent = exponent;
    copy(j->base, base);
    copy(j->power, ec_p256.one);
    j->bit = BITS;
}

void ec_lift_start(ec_map_t *j, const uint8_t x[32])
{
    wipe(j, sizeof *j);
    bn_read(j->x, N, x, 32);
    j->good = reduce(j->x, ec_p256.p);
    mul(j->x, j->x, ec_p256.rr_p);
    curve(j->right, j->x);
    power(j, root, j->right);
    j->stage = LIFT;
}

void ec_map_start(ec_map_t *j, const uint8_t value[48])
{
    wipe(j, sizeof *j);
    fe_t high, u;
    bn_read(high, N, value, 16);
    bn_read(u, N, value + 16, 32);
    reduce(u, ec_p256.p);
    /* high * 2^256 mod p is what entering the Montgomery domain makes. */
    mul(high, high, ec_p256.rr_p);
    add(u, u, high);
    j->odd = u[0] & 1;
    mul(u, u, ec_p256.rr_p);
    /* other = Z u^2, right = Z^2 u^4 + Z u^2 */
    mul(u, u, u);
    add(high, u, u);
    add(u, high, high);
    add(u, u, u);
    add(u, u, high);
    sub(j->other, zero, u);
    mul(j->right, j->other, j->other);
    add(j->right, j->right, j->other);
    power(j, inverse, j->right);
    j->stage = INVERT;
    wipe(high, sizeof high);
    wipe(u, sizeof u);
}

/* Whether j->power is the root of j->right. */
static uint32_t rooted(const ec_map_t *j)
{
    fe_t t;
    mul(t, j->power, j->power);
    uint32_t good = bn_equal(t, j->right, N);
    wipe(t, sizeof t);
    return good;
}

static void next(ec_map_t *j)
{
    fe_t t;
    switch (j->stage) {
    case INVERT:
        add(t, j->power, ec_p256.one);
        mul(t, t, third);
        bn_select(j->x, thirtieth, t, bn_zero(j->right, N), N);
        mul(j->other, j->other, j->x);
        curve(j->right, j->x);
        power(j, root, j->right);
        break;
    case FIRST:
        j->good = rooted(j);
        copy(j->y, j->power);
        curve(j->right, j->other);
        power(j, root, j->right);
        break;
    case SECOND:
        bn_select(j->x, j->x, j->other, j->good, N);
        bn_select(j->y, j->y, j->power, j->good, N);
        j->stage = DONE;
        break;
    default:
        j->good &= rooted(j);
        copy(j->y, j->power);
        j->stage = DONE;
        break;
    }
    if (j->stage != DONE)
        ++j->stage;
    wipe(t, sizeof t);
}

bool ec_map_step(ec_map_t *j, unsigned budget)
{
    enum { COST = 2 * 2 * N * N };
    while (j->stage && j->stage != DONE && budget) {
        if (!j->bit) {
            next(j);
            continue;
        }
        --j->bit;
        mul(j->power, j->power, j->power);
        /* The exponents are public. */
        if (j->exponent[j->bit / 32] >> (j->bit % 32) & 1)
            mul(j->power, j->power, j->base);
        budget = budget > COST ? budget - COST : 0;
    }
    return !j->stage || j->stage == DONE;
}

uint32_t ec_lift_result(ec_map_t *j, uint32_t odd, ec_point_t *p)
{
    fe_t plain, minus;
    uint32_t good = j->stage == DONE ? j->good : 0;
    mul(plain, j->y, bn_one);
    sub(minus, zero, j->y);
    wipe(p, sizeof *p);
    copy(p->x, j->x);
    bn_select(p->y, minus, j->y, 0u - ((plain[0] ^ odd) & 1), N);
    copy(p->z, ec_p256.one);
    wipe(plain, sizeof plain);
    wipe(minus, sizeof minus);
    wipe(j, sizeof *j);
    return good;
}

void ec_map_result(ec_map_t *j, ec_point_t *p)
{
    ec_lift_result(j, j->odd, p);
}

void ec_point_choose(ec_point_t *p, const ec_point_t *other, uint32_t mask)
{
    bn_select(p->x, other->x, p->x, mask, EC_WORDS);
    bn_select(p->y, other->y, p->y, mask, EC_WORDS);
    bn_select(p->z, other->z, p->z, mask, EC_WORDS);
}

void ec_negate(uint8_t point[65])
{
    fe_t y;
    bn_read(y, N, point + 33, 32);
    sub(y, zero, y);
    bn_write(point + 33, 32, y, N);
    wipe(y, sizeof y);
}

void ec_scalar_add(uint8_t r[32], const uint8_t a[32], const uint8_t b[32])
{
    fe_t x, y;
    bn_read(x, N, a, 32);
    bn_read(y, N, b, 32);
    bn_add_mod(x, x, y, ec_p256.n, N);
    bn_write(r, 32, x, N);
    wipe(x, sizeof x);
    wipe(y, sizeof y);
}

void ec_scalar_fold(uint8_t k[32])
{
    fe_t x, m;
    bn_read(x, N, k, 32);
    bn_sub(m, ec_p256.n, bn_one, N);
    reduce(x, m);
    bn_add(x, x, bn_one, N);
    bn_write(k, 32, x, N);
    wipe(x, sizeof x);
}
