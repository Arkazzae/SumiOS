/* The numbers and points that WPA3's key exchange asks of its cryptography
 * (src/crypto/crypto.h of wpa_supplicant), on crypto/bn.c and crypto/ec.c.
 * One group: 19, P-256, the one that every WPA3 device must have.
 *
 * A number has 384 bits whatever its value, for the 48 octets that the hash to
 * a point reduces. All of them take the same steps for any value, with two
 * exceptions that see no secret: the exponent of a power, which the callers
 * derive from p alone, and a count to shift by. */
#include "utils/includes.h"
#include "utils/common.h"
#include "crypto/crypto.h"
#include "crypto/dh_groups.h"
#include "../../crypto/bn.h"
#include "../../crypto/ec.h"
#include "../../crypto/ec_curve.h"

enum { WORDS = 12, FIELD = 8, BYTES = 32, P256 = 19 };
struct crypto_bignum {
    uint32_t w[WORDS];
};
struct crypto_ec_point {
    ec_point_t p;
};
struct crypto_ec {
    struct crypto_bignum p, n, a, b;
};

/* FIPS 186-4 D.1.2.3, a = p - 3. */
static const struct crypto_ec p256 = {
    .p.w = {0xffffffff, 0xffffffff, 0xffffffff, 0, 0, 0, 1, 0xffffffff},
    .n.w = {0xfc632551, 0xf3b9cac2, 0xa7179e84, 0xbce6faad, 0xffffffff, 0xffffffff, 0, 0xffffffff},
    .a.w = {0xfffffffc, 0xffffffff, 0xffffffff, 0, 0, 0, 1, 0xffffffff},
    .b.w = {0x27d2604b, 0x3bce3c3e, 0xcc53b0f6, 0x651d06b0, 0x769886bc, 0xb3ebbd55, 0xaa3a93e7, 0x5ac635d8},
};

struct crypto_bignum *crypto_bignum_init(void)
{
    return os_zalloc(sizeof(struct crypto_bignum));
}

/* `clear` says whether it was a secret. Clearing costs less than asking. */
void crypto_bignum_deinit(struct crypto_bignum *n, int clear)
{
    (void)clear;
    if (n)
        forced_memzero(n, sizeof *n);
    os_free(n);
}

struct crypto_bignum *crypto_bignum_init_set(const u8 *buf, size_t len)
{
    struct crypto_bignum *n = crypto_bignum_init();
    if (n && !bn_read(n->w, WORDS, buf, len)) {
        crypto_bignum_deinit(n, 1);
        return NULL;
    }
    return n;
}

struct crypto_bignum *crypto_bignum_init_uint(unsigned int val)
{
    struct crypto_bignum *n = crypto_bignum_init();
    if (n)
        n->w[0] = val;
    return n;
}

/* The octets written: `padlen`, or as few as hold it when that is 0. */
int crypto_bignum_to_bin(const struct crypto_bignum *a, u8 *buf, size_t buflen, size_t padlen)
{
    u8 all[4 * WORDS];
    size_t size = padlen;
    bn_write(all, sizeof all, a->w, WORDS);
    if (!size)
        for (size = sizeof all; size && !all[sizeof all - size]; --size)
            ;
    unsigned lost = 0;
    for (size_t i = 0; i + size < sizeof all; ++i)
        lost |= all[i];
    bool fits = !lost && size <= buflen;
    if (fits) {
        size_t zeros = size > sizeof all ? size - sizeof all : 0;
        os_memset(buf, 0, zeros);
        os_memcpy(buf + zeros, all + sizeof all - (size - zeros), size - zeros);
    }
    forced_memzero(all, sizeof all);
    return fits ? (int)size : -1;
}

int crypto_bignum_add(const struct crypto_bignum *a, const struct crypto_bignum *b, struct crypto_bignum *c)
{
    return bn_add(c->w, a->w, b->w, WORDS) ? -1 : 0;
}

/* There are no numbers below zero. */
int crypto_bignum_sub(const struct crypto_bignum *a, const struct crypto_bignum *b, struct crypto_bignum *c)
{
    return bn_sub(c->w, a->w, b->w, WORDS) ? -1 : 0;
}

/* One bit of `a` at a time, with a subtraction for each. */
int crypto_bignum_mod(const struct crypto_bignum *a, const struct crypto_bignum *b, struct crypto_bignum *c)
{
    if (b->w[WORDS - 1] >> 31 || bn_zero(b->w, WORDS))
        return -1;
    struct crypto_bignum r = {0}, d;
    for (unsigned bit = 32 * WORDS; bit--;) {
        bn_add(r.w, r.w, r.w, WORDS);
        r.w[0] |= a->w[bit / 32] >> bit % 32 & 1;
        uint32_t below = 0u - bn_sub(d.w, r.w, b->w, WORDS);
        bn_select(r.w, r.w, d.w, below, WORDS);
    }
    *c = r;
    forced_memzero(&r, sizeof r);
    forced_memzero(&d, sizeof d);
    return 0;
}

int crypto_bignum_addmod(const struct crypto_bignum *a, const struct crypto_bignum *b,
                         const struct crypto_bignum *c, struct crypto_bignum *d)
{
    return crypto_bignum_add(a, b, d) ? -1 : crypto_bignum_mod(d, c, d);
}

/* Division is for the groups that are not here. */
int crypto_bignum_div(const struct crypto_bignum *a, const struct crypto_bignum *b, struct crypto_bignum *c)
{
    (void)a;
    (void)b;
    (void)c;
    return -1;
}

int crypto_bignum_rshift(const struct crypto_bignum *a, int n, struct crypto_bignum *r)
{
    if (n < 0 || n >= 32 * WORDS)
        return -1;
    struct crypto_bignum from = *a;
    for (unsigned i = 0, by = (unsigned)n; i < WORDS; ++i) {
        uint64_t two = 0;
        for (unsigned j = 0; j < 2; ++j)
            if (i + by / 32 + j < WORDS)
                two |= (uint64_t)from.w[i + by / 32 + j] << 32 * j;
        r->w[i] = (uint32_t)(two >> by % 32);
    }
    forced_memzero(&from, sizeof from);
    return 0;
}

int crypto_bignum_cmp(const struct crypto_bignum *a, const struct crypto_bignum *b)
{
    return (int)(bn_less(b->w, a->w, WORDS) & 1) - (int)(bn_less(a->w, b->w, WORDS) & 1);
}

int crypto_bignum_is_zero(const struct crypto_bignum *a)
{
    return (int)(bn_zero(a->w, WORDS) & 1);
}

int crypto_bignum_is_one(const struct crypto_bignum *a)
{
    return (int)(bn_equal(a->w, bn_one, WORDS) & 1);
}

int crypto_bignum_is_odd(const struct crypto_bignum *a)
{
    return (int)(a->w[0] & 1);
}

/* Below m, by trying again: a number of 256 random bits is too large once in
 * 2^32 times. For a modulus of 256 bits. */
int crypto_bignum_rand(struct crypto_bignum *r, const struct crypto_bignum *m)
{
    if (!bn_zero(m->w + FIELD, WORDS - FIELD) || !(m->w[FIELD - 1] >> 31))
        return -1;
    os_memset(r, 0, sizeof *r);
    for (unsigned tries = 0; tries < 16; ++tries) {
        u8 bytes[BYTES];
        if (os_get_random(bytes, sizeof bytes))
            break;
        bn_read(r->w, FIELD, bytes, sizeof bytes);
        forced_memzero(bytes, sizeof bytes);
        if (bn_less(r->w, m->w, WORDS))
            return 0;
    }
    os_memset(r, 0, sizeof *r);
    return -1;
}

/* What follows calculates modulo p, and only that. */
static bool field(const struct crypto_bignum *m)
{
    return bn_equal(m->w, p256.p.w, WORDS);
}

static void mont(uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    bn_mont(r, a, b, ec_p256.p, ec_p256.factor_p, FIELD);
}

/* Into the Montgomery domain. The product is below p for any a of 256 bits. */
static bool enter(uint32_t r[FIELD], const struct crypto_bignum *a)
{
    if (!bn_zero(a->w + FIELD, WORDS - FIELD))
        return false;
    mont(r, a->w, ec_p256.rr_p);
    return true;
}

static void put(struct crypto_bignum *n, const uint32_t w[FIELD])
{
    os_memset(n, 0, sizeof *n);
    os_memcpy(n->w, w, 4 * FIELD);
}

int crypto_bignum_mulmod(const struct crypto_bignum *a, const struct crypto_bignum *b,
                         const struct crypto_bignum *c, struct crypto_bignum *d)
{
    uint32_t x[FIELD], y[FIELD];
    bool ok = field(c) && enter(x, a) && enter(y, b);
    if (ok) {
        mont(x, x, y);
        mont(x, x, bn_one);
        put(d, x);
    }
    forced_memzero(x, sizeof x);
    forced_memzero(y, sizeof y);
    return ok ? 0 : -1;
}

int crypto_bignum_sqrmod(const struct crypto_bignum *a, const struct crypto_bignum *b, struct crypto_bignum *c)
{
    return crypto_bignum_mulmod(a, a, b, c);
}

/* The bits of the exponent decide what is done: never give it a secret. */
int crypto_bignum_exptmod(const struct crypto_bignum *a, const struct crypto_bignum *b,
                          const struct crypto_bignum *c, struct crypto_bignum *d)
{
    uint32_t base[FIELD], power[FIELD];
    bool ok = field(c) && enter(base, a);
    if (ok) {
        unsigned bit = 32 * WORDS;
        while (bit && !(b->w[(bit - 1) / 32] >> (bit - 1) % 32 & 1))
            --bit;
        os_memcpy(power, ec_p256.one, sizeof power);
        while (bit--) {
            mont(power, power, power);
            if (b->w[bit / 32] >> bit % 32 & 1)
                mont(power, power, base);
        }
        mont(power, power, bn_one);
        put(d, power);
    }
    forced_memzero(base, sizeof base);
    forced_memzero(power, sizeof power);
    return ok ? 0 : -1;
}

/* a^(p - 2). Zero has no inverse. */
int crypto_bignum_inverse(const struct crypto_bignum *a, const struct crypto_bignum *b, struct crypto_bignum *c)
{
    struct crypto_bignum e = p256.p;
    e.w[0] -= 2;
    return crypto_bignum_exptmod(a, &e, b, c) || bn_zero(c->w, WORDS) ? -1 : 0;
}

/* a^((p - 1) / 2) is 1 for a square, 0 for zero and p - 1 for the rest. */
int crypto_bignum_legendre(const struct crypto_bignum *a, const struct crypto_bignum *p)
{
    struct crypto_bignum e, power;
    if (crypto_bignum_rshift(&p256.p, 1, &e) || crypto_bignum_exptmod(a, &e, p, &power))
        return -2;
    int one = crypto_bignum_is_one(&power), zero = crypto_bignum_is_zero(&power);
    forced_memzero(&power, sizeof power);
    return 2 * one + zero - 1;
}

/* The other family of groups, without curves. */
const struct dh_group *dh_groups_get(int id)
{
    (void)id;
    return NULL;
}

struct crypto_ec *crypto_ec_init(int group)
{
    return group == P256 ? (struct crypto_ec *)(uintptr_t)&p256 : NULL;
}

void crypto_ec_deinit(struct crypto_ec *e) { (void)e; }
size_t crypto_ec_prime_len(struct crypto_ec *e) { (void)e; return BYTES; }
size_t crypto_ec_prime_len_bits(struct crypto_ec *e) { (void)e; return 8 * BYTES; }
size_t crypto_ec_order_len(struct crypto_ec *e) { (void)e; return BYTES; }
const struct crypto_bignum *crypto_ec_get_prime(struct crypto_ec *e) { return &e->p; }
const struct crypto_bignum *crypto_ec_get_order(struct crypto_ec *e) { return &e->n; }
const struct crypto_bignum *crypto_ec_get_b(struct crypto_ec *e) { return &e->b; }

/* The caller frees this one, unlike the others. */
struct crypto_bignum *crypto_ec_get_a(struct crypto_ec *e)
{
    struct crypto_bignum *a = crypto_bignum_init();
    if (a)
        *a = e->a;
    return a;
}

/* 0 : 1 : 0. The sum of anything and 0 : 0 : 0 would be that again. */
static void infinite(ec_point_t *p)
{
    os_memset(p, 0, sizeof *p);
    p->y[0] = 1;
}

struct crypto_ec_point *crypto_ec_point_init(struct crypto_ec *e)
{
    (void)e;
    struct crypto_ec_point *p = os_malloc(sizeof *p);
    if (p)
        infinite(&p->p);
    return p;
}

void crypto_ec_point_deinit(struct crypto_ec_point *p, int clear)
{
    (void)clear;
    if (p)
        forced_memzero(p, sizeof *p);
    os_free(p);
}

int crypto_ec_point_to_bin(struct crypto_ec *e, const struct crypto_ec_point *point, u8 *x, u8 *y)
{
    (void)e;
    u8 bytes[1 + 2 * BYTES];
    bool ok = ec_point_write(&ec_p256, &point->p, bytes);
    if (ok && x)
        os_memcpy(x, bytes + 1, BYTES);
    if (ok && y)
        os_memcpy(y, bytes + 1 + BYTES, BYTES);
    forced_memzero(bytes, sizeof bytes);
    return ok ? 0 : -1;
}

/* Refuses what is not on the curve, so no such point ever exists here. */
struct crypto_ec_point *crypto_ec_point_from_bin(struct crypto_ec *e, const u8 *val)
{
    struct crypto_ec_point *point = crypto_ec_point_init(e);
    u8 bytes[1 + 2 * BYTES] = {4};
    os_memcpy(bytes + 1, val, 2 * BYTES);
    if (point && !ec_point_read(&ec_p256, &point->p, bytes, sizeof bytes)) {
        crypto_ec_point_deinit(point, 1);
        point = NULL;
    }
    forced_memzero(bytes, sizeof bytes);
    return point;
}

int crypto_ec_point_add(struct crypto_ec *e, const struct crypto_ec_point *a,
                        const struct crypto_ec_point *b, struct crypto_ec_point *c)
{
    (void)e;
    ec_add(&ec_p256, &c->p, &a->p, &b->p);
    return 0;
}

/* The job is on the heap: it would be a ninth of the driver's stack. */
int crypto_ec_point_mul(struct crypto_ec *e, const struct crypto_ec_point *p,
                        const struct crypto_bignum *b, struct crypto_ec_point *res)
{
    (void)e;
    u8 bytes[1 + 2 * BYTES];
    int ret = -1;
    ec_job_t *job = os_malloc(sizeof *job);
    if (job && crypto_bignum_to_bin(b, bytes, BYTES, BYTES) == BYTES && ec_scalar_ok(&ec_p256, bytes)) {
        ec_mul_start(job, &ec_p256, bytes, &p->p);
        while (!ec_step(job, UINT32_MAX))
            ;
        /* Only the point at infinity has no octets. */
        if (!ec_mul_result(job, bytes))
            infinite(&res->p);
        else if (!ec_point_read(&ec_p256, &res->p, bytes, sizeof bytes))
            goto out;
        ret = 0;
    }
out:
    if (job)
        ec_clear(job);
    os_free(job);
    forced_memzero(bytes, sizeof bytes);
    return ret;
}

int crypto_ec_point_invert(struct crypto_ec *e, struct crypto_ec_point *p)
{
    (void)e;
    static const uint32_t zero[FIELD];
    bn_sub_mod(p->p.y, zero, p->p.y, ec_p256.p, FIELD);
    return 0;
}

/* x^3 - 3x + b */
struct crypto_bignum *crypto_ec_point_compute_y_sqr(struct crypto_ec *e, const struct crypto_bignum *x)
{
    (void)e;
    uint32_t t[FIELD], u[FIELD];
    struct crypto_bignum *y = crypto_bignum_init();
    if (y && enter(t, x)) {
        mont(u, t, t);
        mont(u, u, t);
        for (unsigned i = 0; i < 3; ++i)
            bn_sub_mod(u, u, t, ec_p256.p, FIELD);
        bn_add_mod(u, u, ec_p256.b, ec_p256.p, FIELD);
        mont(u, u, bn_one);
        put(y, u);
    } else {
        crypto_bignum_deinit(y, 1);
        y = NULL;
    }
    forced_memzero(t, sizeof t);
    forced_memzero(u, sizeof u);
    return y;
}

int crypto_ec_point_is_at_infinity(struct crypto_ec *e, const struct crypto_ec_point *p)
{
    (void)e;
    return (int)(bn_zero(p->p.z, FIELD) & 1);
}

int crypto_ec_point_is_on_curve(struct crypto_ec *e, const struct crypto_ec_point *p)
{
    return !crypto_ec_point_is_at_infinity(e, p);
}

/* 0 when they are the same: x1 z2 = x2 z1 and y1 z2 = y2 z1. That holds for the
 * one at infinity too, whose y is never 0. */
int crypto_ec_point_cmp(const struct crypto_ec *e, const struct crypto_ec_point *a, const struct crypto_ec_point *b)
{
    (void)e;
    uint32_t l[FIELD], r[FIELD], same;
    mont(l, a->p.x, b->p.z);
    mont(r, b->p.x, a->p.z);
    same = bn_equal(l, r, FIELD);
    mont(l, a->p.y, b->p.z);
    mont(r, b->p.y, a->p.z);
    same &= bn_equal(l, r, FIELD);
    forced_memzero(l, sizeof l);
    forced_memzero(r, sizeof r);
    return same ? 0 : 1;
}
