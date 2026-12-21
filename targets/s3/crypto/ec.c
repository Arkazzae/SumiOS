/* Field and scalar arithmetic use the shared Montgomery product. Point
 * addition is Algorithm 4 of Renes, Costello and Batina, "Complete
 * addition formulas for prime order elliptic curves" (2016), which has no
 * exceptional cases. Doubling is addition of a point to itself. */
#include "ec.h"
#include "bn.h"

struct ec_curve {
    unsigned words;
    uint32_t factor_p, factor_n;
    uint32_t p[EC_WORDS], n[EC_WORDS], rr_p[EC_WORDS], rr_n[EC_WORDS], one[EC_WORDS];
    uint32_t b[EC_WORDS], gx[EC_WORDS], gy[EC_WORDS];
};

/* Montgomery-domain constants: rr = R^2, one = R, b, gx, gy times R. */
const ec_curve_t ec_p256 = {
    .words = 8, .factor_p = 0x00000001, .factor_n = 0xee00bc4f,
    .p = {0xffffffff, 0xffffffff, 0xffffffff, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0xffffffff},
    .n = {0xfc632551, 0xf3b9cac2, 0xa7179e84, 0xbce6faad, 0xffffffff, 0xffffffff, 0x00000000, 0xffffffff},
    .rr_p = {0x00000003, 0x00000000, 0xffffffff, 0xfffffffb, 0xfffffffe, 0xffffffff, 0xfffffffd, 0x00000004},
    .rr_n = {0xbe79eea2, 0x83244c95, 0x49bd6fa6, 0x4699799c, 0x2b6bec59, 0x2845b239, 0xf3d95620, 0x66e12d94},
    .one = {0x00000001, 0x00000000, 0x00000000, 0xffffffff, 0xffffffff, 0xffffffff, 0xfffffffe, 0x00000000},
    .b = {0x29c4bddf, 0xd89cdf62, 0x78843090, 0xacf005cd, 0xf7212ed6, 0xe5a220ab, 0x04874834, 0xdc30061d},
    .gx = {0x18a9143c, 0x79e730d4, 0x5fedb601, 0x75ba95fc, 0x77622510, 0x79fb732b, 0xa53755c6, 0x18905f76},
    .gy = {0xce95560a, 0xddf25357, 0xba19e45c, 0x8b4ab8e4, 0xdd21f325, 0xd2e88688, 0x25885d85, 0x8571ff18},
};

const ec_curve_t ec_p384 = {
    .words = 12, .factor_p = 0x00000001, .factor_n = 0xe88fdc45,
    .p = {0xffffffff, 0x00000000, 0x00000000, 0xffffffff, 0xfffffffe, 0xffffffff,
          0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff},
    .n = {0xccc52973, 0xecec196a, 0x48b0a77a, 0x581a0db2, 0xf4372ddf, 0xc7634d81,
          0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff},
    .rr_p = {0x00000001, 0xfffffffe, 0x00000000, 0x00000002, 0x00000000, 0xfffffffe,
             0x00000000, 0x00000002, 0x00000001, 0x00000000, 0x00000000, 0x00000000},
    .rr_n = {0x19b409a9, 0x2d319b24, 0xdf1aa419, 0xff3d81e5, 0xfcb82947, 0xbc3e483a,
             0x4aab1cc5, 0xd40d4917, 0x28266895, 0x3fb05b7a, 0x2b39bf21, 0x0c84ee01},
    .one = {0x00000001, 0xffffffff, 0xffffffff, 0x00000000, 0x00000001, 0x00000000,
            0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x00000000},
    .b = {0x9d412dcc, 0x08118871, 0x7a4c32ec, 0xf729add8, 0x1920022e, 0x77f2209b,
          0x94938ae2, 0xe3374bee, 0x1f022094, 0xb62b21f4, 0x604fbff9, 0xcd08114b},
    .gx = {0x49c0b528, 0x3dd07566, 0xa0d6ce38, 0x20e378e2, 0x541b4d6e, 0x879c3afc,
           0x59a30eff, 0x64548684, 0x614ede2b, 0x812ff723, 0x299e1513, 0x4d3aadc2},
    .gy = {0x4b03a4fe, 0x23043dad, 0x7bb4a9ac, 0xa1bfa8bf, 0x2e83b050, 0x8bade756,
           0x68f4ffd9, 0xc6c35219, 0x3969a840, 0xdd800226, 0x5a15c5e9, 0x2b78abc2},
};

enum { MUL = 1, VERIFY, SIGN };
typedef uint32_t fe_t[EC_WORDS];

static void wipe(void *p, size_t n)
{
    volatile uint8_t *bytes = p;
    while (n--)
        *bytes++ = 0;
}

size_t ec_size(const ec_curve_t *c)
{
    return 4 * c->words;
}

static void mul(const ec_curve_t *c, uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    bn_mont(r, a, b, c->p, c->factor_p, c->words);
}

static void add(const ec_curve_t *c, uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    bn_add_mod(r, a, b, c->p, c->words);
}

static void sub(const ec_curve_t *c, uint32_t *r, const uint32_t *a, const uint32_t *b)
{
    bn_sub_mod(r, a, b, c->p, c->words);
}

static void copy(uint32_t *r, const uint32_t *a, unsigned n)
{
    for (unsigned i = 0; i < n; ++i)
        r[i] = a[i];
}

void ec_add(const ec_curve_t *c, ec_point_t *out, const ec_point_t *p, const ec_point_t *q)
{
    fe_t t0, t1, t2, t3, t4, x3, y3, z3;
    mul(c, t0, p->x, q->x);
    mul(c, t1, p->y, q->y);
    mul(c, t2, p->z, q->z);
    add(c, t3, p->x, p->y);
    add(c, t4, q->x, q->y);
    mul(c, t3, t3, t4);
    add(c, t4, t0, t1);
    sub(c, t3, t3, t4);
    add(c, t4, p->y, p->z);
    add(c, x3, q->y, q->z);
    mul(c, t4, t4, x3);
    add(c, x3, t1, t2);
    sub(c, t4, t4, x3);
    add(c, x3, p->x, p->z);
    add(c, y3, q->x, q->z);
    mul(c, x3, x3, y3);
    add(c, y3, t0, t2);
    sub(c, y3, x3, y3);
    mul(c, z3, c->b, t2);
    sub(c, x3, y3, z3);
    add(c, z3, x3, x3);
    add(c, x3, x3, z3);
    sub(c, z3, t1, x3);
    add(c, x3, t1, x3);
    mul(c, y3, c->b, y3);
    add(c, t1, t2, t2);
    add(c, t2, t1, t2);
    sub(c, y3, y3, t2);
    sub(c, y3, y3, t0);
    add(c, t1, y3, y3);
    add(c, y3, t1, y3);
    add(c, t1, t0, t0);
    add(c, t0, t1, t0);
    sub(c, t0, t0, t2);
    mul(c, t1, t4, y3);
    mul(c, t2, t0, y3);
    mul(c, y3, x3, z3);
    add(c, y3, y3, t2);
    mul(c, x3, t3, x3);
    sub(c, x3, x3, t1);
    mul(c, z3, t4, z3);
    mul(c, t1, t3, t0);
    add(c, z3, z3, t1);
    copy(out->x, x3, c->words);
    copy(out->y, y3, c->words);
    copy(out->z, z3, c->words);
    wipe(t0, sizeof t0);
    wipe(t1, sizeof t1);
    wipe(t2, sizeof t2);
    wipe(t3, sizeof t3);
    wipe(t4, sizeof t4);
}

static void identity(const ec_curve_t *c, ec_point_t *p)
{
    for (unsigned i = 0; i < EC_WORDS; ++i)
        p->x[i] = p->z[i] = 0;
    copy(p->y, c->one, EC_WORDS);
}

static void generator(const ec_curve_t *c, ec_point_t *p)
{
    copy(p->x, c->gx, EC_WORDS);
    copy(p->y, c->gy, EC_WORDS);
    copy(p->z, c->one, EC_WORDS);
}

static void select_point(const ec_curve_t *c, ec_point_t *r, const ec_point_t *a, uint32_t mask)
{
    bn_select(r->x, a->x, r->x, mask, c->words);
    bn_select(r->y, a->y, r->y, mask, c->words);
    bn_select(r->z, a->z, r->z, mask, c->words);
}

/* Into and out of the Montgomery domain of p or n. */
static void enter(const ec_curve_t *c, bool order, uint32_t *r, const uint32_t *a)
{
    if (order)
        bn_mont(r, a, c->rr_n, c->n, c->factor_n, c->words);
    else
        bn_mont(r, a, c->rr_p, c->p, c->factor_p, c->words);
}

static void leave(const ec_curve_t *c, bool order, uint32_t *r, const uint32_t *a)
{
    if (order)
        bn_mont(r, a, bn_one, c->n, c->factor_n, c->words);
    else
        bn_mont(r, a, bn_one, c->p, c->factor_p, c->words);
}

static bool read_below(const ec_curve_t *c, uint32_t *x, const uint8_t *bytes, const uint32_t *limit)
{
    return bn_read(x, c->words, bytes, ec_size(c)) && bn_less(x, limit, c->words);
}

bool ec_scalar_ok(const ec_curve_t *c, const uint8_t *k)
{
    fe_t x;
    bool ok = bn_read(x, c->words, k, ec_size(c));
    uint32_t good = bn_less(x, c->n, c->words) & ~bn_zero(x, c->words);
    wipe(x, sizeof x);
    return ok & (good != 0);
}

bool ec_point_read(const ec_curve_t *c, ec_point_t *p, const uint8_t *bytes, size_t size)
{
    size_t n = ec_size(c);
    fe_t x, y, left, right, t;
    if (size != 1 + 2 * n || bytes[0] != 4 || !read_below(c, x, bytes + 1, c->p) ||
        !read_below(c, y, bytes + 1 + n, c->p))
        return false;
    enter(c, false, p->x, x);
    enter(c, false, p->y, y);
    copy(p->z, c->one, EC_WORDS);
    /* y^2 = x^3 - 3x + b */
    mul(c, left, p->y, p->y);
    mul(c, t, p->x, p->x);
    mul(c, right, t, p->x);
    sub(c, right, right, p->x);
    sub(c, right, right, p->x);
    sub(c, right, right, p->x);
    add(c, right, right, c->b);
    return bn_equal(left, right, c->words) != 0;
}

/* a^(m - 2) mod m for prime m, one exponent bit at a time, top first. */
static void invert_bit(const ec_curve_t *c, bool order, uint32_t *acc, const uint32_t *a, unsigned bit)
{
    const uint32_t *m = order ? c->n : c->p;
    uint32_t factor = order ? c->factor_n : c->factor_p;
    fe_t e;
    uint32_t two[EC_WORDS] = {2};
    bn_sub(e, m, two, c->words);
    bn_mont(acc, acc, acc, m, factor, c->words);
    if ((e[bit / 32] >> (bit % 32)) & 1)
        bn_mont(acc, acc, a, m, factor, c->words);
}

static void invert(const ec_curve_t *c, bool order, uint32_t *r, const uint32_t *a)
{
    fe_t acc;
    if (order) {
            bn_mont(acc, c->rr_n, bn_one, c->n, c->factor_n, c->words);
    } else {
        copy(acc, c->one, EC_WORDS);
    }
    for (unsigned bit = 32 * c->words; bit-- > 0;)
        invert_bit(c, order, acc, a, bit);
    copy(r, acc, c->words);
    wipe(acc, sizeof acc);
}

static bool affine(const ec_curve_t *c, const ec_point_t *p, const uint32_t *inverse, uint8_t *out)
{
    size_t n = ec_size(c);
    fe_t t;
    out[0] = 4;
    mul(c, t, p->x, inverse);
    leave(c, false, t, t);
    bn_write(out + 1, n, t, c->words);
    mul(c, t, p->y, inverse);
    leave(c, false, t, t);
    bn_write(out + 1 + n, n, t, c->words);
    wipe(t, sizeof t);
    return !bn_zero(p->z, c->words);
}

bool ec_point_write(const ec_curve_t *c, const ec_point_t *p, uint8_t *bytes)
{
    fe_t inverse;
    invert(c, false, inverse, p->z);
    return affine(c, p, inverse, bytes);
}

void ec_clear(ec_job_t *j)
{
    wipe(j, sizeof *j);
}

void ec_mul_start(ec_job_t *j, const ec_curve_t *c, const uint8_t *k, const ec_point_t *p)
{
    ec_clear(j);
    j->curve = c;
    j->kind = MUL;
    bn_read(j->k, c->words, k, ec_size(c));
    if (p)
        j->a = *p;
    else
        generator(c, &j->a);
    identity(c, &j->r);
    j->bit = 32 * c->words;
}

/* The leftmost bits of the hash, reduced once below n. */
static void digest(const ec_curve_t *c, uint32_t *z, const uint8_t *hash, size_t size)
{
    fe_t d;
    size_t n = ec_size(c);
    bn_read(z, c->words, hash, size < n ? size : n);
    uint32_t borrow = bn_sub(d, z, c->n, c->words);
    bn_select(z, z, d, 0u - borrow, c->words);
}

bool ec_verify_start(ec_job_t *j, const ec_curve_t *c, const ec_point_t *q, const uint8_t *hash,
                     size_t hash_size, const uint8_t *r, const uint8_t *s)
{
    ec_clear(j);
    j->curve = c;
    if (!ec_scalar_ok(c, r) || !ec_scalar_ok(c, s))
        return false;
    j->kind = VERIFY;
    j->a = *q;
    bn_read(j->u, c->words, r, ec_size(c));
    bn_read(j->v, c->words, s, ec_size(c));
    enter(c, true, j->v, j->v);
    digest(c, j->l, hash, hash_size);
    bn_mont(j->w, c->rr_n, bn_one, c->n, c->factor_n, c->words);
    j->bit = 32 * c->words;
    return true;
}

bool ec_sign_start(ec_job_t *j, const ec_curve_t *c, const uint8_t *d, const uint8_t *k,
                   const uint8_t *hash, size_t hash_size)
{
    ec_clear(j);
    if (!ec_scalar_ok(c, d) || !ec_scalar_ok(c, k))
        return false;
    ec_mul_start(j, c, k, NULL);
    j->kind = SIGN;
    bn_read(j->l, c->words, d, ec_size(c));
    digest(c, j->u, hash, hash_size);
    return true;
}

/* One bit of the constant-time double-and-add-always ladder. */
static void ladder(ec_job_t *j, unsigned bit)
{
    const ec_curve_t *c = j->curve;
    ec_point_t t;
    ec_add(c, &j->r, &j->r, &j->r);
    ec_add(c, &t, &j->r, &j->a);
    select_point(c, &j->r, &t, 0u - ((j->k[bit / 32] >> (bit % 32)) & 1));
    wipe(&t, sizeof t);
}

/* Shamir's trick for public scalars: r = 2r + {0, G, Q, G + Q}. */
static void pair(ec_job_t *j, unsigned bit)
{
    const ec_curve_t *c = j->curve;
    ec_add(c, &j->r, &j->r, &j->r);
    unsigned g = (j->k[bit / 32] >> (bit % 32)) & 1, q = (j->l[bit / 32] >> (bit % 32)) & 1;
    if (g && q) {
        ec_add(c, &j->r, &j->r, &j->b);
    } else if (q) {
        ec_add(c, &j->r, &j->r, &j->a);
    } else if (g) {
        ec_point_t base;
        generator(c, &base);
        ec_add(c, &j->r, &j->r, &base);
    }
}

/* Stages: MUL ladder, inversion of Z; VERIFY inversion of s, ladder;
 * SIGN ladder, inversion of Z, inversion of k. */
bool ec_step(ec_job_t *j, unsigned budget)
{
    const ec_curve_t *c = j->curve;
    unsigned bits = 32 * c->words;
    while (j->kind && budget) {
        bool laddering = (j->kind != VERIFY && j->stage == 0) || (j->kind == VERIFY && j->stage == 1);
        if (j->bit) {
            --j->bit;
            if (laddering) {
                if (j->kind == VERIFY)
                    pair(j, j->bit);
                else
                    ladder(j, j->bit);
                unsigned cost = 26 * 2 * c->words * c->words;
                budget = budget > cost ? budget - cost : 0;
            } else {
                bool order = (j->kind == VERIFY && j->stage == 0) || j->stage == 2;
                invert_bit(c, order, j->w, j->v, j->bit);
                unsigned cost = 2 * 2 * c->words * c->words;
                budget = budget > cost ? budget - cost : 0;
            }
            continue;
        }
        /* A stage is over. */
        if (j->kind == VERIFY && j->stage == 0) {
            /* u1 = z / s and u2 = r / s, back out of the Montgomery domain. */
            fe_t t;
            enter(c, true, t, j->l);
            bn_mont(t, t, j->w, c->n, c->factor_n, c->words);
            leave(c, true, j->k, t);
            enter(c, true, t, j->u);
            bn_mont(t, t, j->w, c->n, c->factor_n, c->words);
            leave(c, true, j->l, t);
            ec_point_t g;
            generator(c, &g);
            ec_add(c, &j->b, &g, &j->a);
            identity(c, &j->r);
        } else if (j->stage == 0 || (j->kind == SIGN && j->stage == 1)) {
            if (j->kind == MUL || j->stage == 0) {
                /* Invert Z of the product. */
                copy(j->v, j->r.z, EC_WORDS);
                copy(j->w, c->one, EC_WORDS);
            } else {
                /* r = x mod n, then invert k modulo n. */
                fe_t x, d;
                mul(c, x, j->r.x, j->w);
                leave(c, false, x, x);
                uint32_t borrow = bn_sub(d, x, c->n, c->words);
                bn_select(j->r.x, x, d, 0u - borrow, c->words);
                enter(c, true, j->v, j->k);
                            bn_mont(j->w, c->rr_n, bn_one, c->n, c->factor_n, c->words);
                wipe(x, sizeof x);
                wipe(d, sizeof d);
            }
        } else {
            j->stage = 0xff;
            break;
        }
        ++j->stage;
        j->bit = bits;
    }
    return !j->kind || j->stage == 0xff;
}

bool ec_mul_result(ec_job_t *j, uint8_t *point)
{
    bool ok = j->kind == MUL && j->stage == 0xff && affine(j->curve, &j->r, j->w, point);
    ec_clear(j);
    return ok;
}

bool ec_verify_result(ec_job_t *j)
{
    const ec_curve_t *c = j->curve;
    if (j->kind != VERIFY || j->stage != 0xff || bn_zero(j->r.z, c->words)) {
        ec_clear(j);
        return false;
    }
    /* x(R) mod n = r, checked as X = r * Z or, when r + n < p, X = (r + n) * Z. */
    fe_t t, rn;
    enter(c, false, t, j->u);
    mul(c, t, t, j->r.z);
    bool ok = bn_equal(t, j->r.x, c->words) != 0;
    if (!bn_add(rn, j->u, c->n, c->words) && bn_less(rn, c->p, c->words)) {
        enter(c, false, t, rn);
        mul(c, t, t, j->r.z);
        ok |= bn_equal(t, j->r.x, c->words) != 0;
    }
    ec_clear(j);
    return ok;
}

bool ec_sign_result(ec_job_t *j, uint8_t *r, uint8_t *s)
{
    const ec_curve_t *c = j->curve;
    if (j->kind != SIGN || j->stage != 0xff) {
        ec_clear(j);
        return false;
    }
    /* s = (z + r d) / k mod n, with r kept in r.x and 1 / k in w. */
    fe_t a, b;
    enter(c, true, a, j->r.x);
    enter(c, true, b, j->l);
    bn_mont(a, a, b, c->n, c->factor_n, c->words);
    enter(c, true, b, j->u);
    bn_add_mod(a, a, b, c->n, c->words);
    bn_mont(a, a, j->w, c->n, c->factor_n, c->words);
    leave(c, true, a, a);
    bool ok = !bn_zero(a, c->words) && !bn_zero(j->r.x, c->words);
    bn_write(r, ec_size(c), j->r.x, c->words);
    bn_write(s, ec_size(c), a, c->words);
    wipe(a, sizeof a);
    wipe(b, sizeof b);
    ec_clear(j);
    return ok;
}
