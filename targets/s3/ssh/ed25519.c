/* Ed25519, RFC 8032 sections 5.1.6 and 5.1.7. Points are extended
 * twisted Edwards coordinates (X:Y:Z:T) with x = X/Z, y = Y/Z, xy = T/Z,
 * on -x^2 + y^2 = 1 + d x^2 y^2. Field elements are the X25519 ones from
 * tls/curve.c. Constants are carried 15-bit limbs. */
#include "ed25519.h"
#include "../crypto/bn.h"
#include "../crypto/sha512.h"

static const fe_t D = {30883, 9906, 14120, 12122, 2743, 10299, 4944, 14341, 6144,
                       29649, 26077, 14851, 14540, 32718, 2779, 13943, 20995};
static const fe_t D2 = {29017, 19813, 28240, 24244, 5486, 20598, 9888, 28682, 12288,
                        26530, 19387, 29703, 29080, 32668, 5559, 27886, 9222};
static const fe_t SQRT_M1 = {8368, 5149, 27805, 10096, 18316, 9724, 427, 8588, 10031,
                             30639, 25847, 26628, 12980, 15329, 5104, 4672, 11139};
static const ed_point_t B = {
    {21786, 7755, 13698, 19121, 31532, 9396, 22565, 5731, 23657, 11704, 18423, 10001, 27658, 19071, 29531, 7017, 8553},
    {26200, 19660, 6553, 13107, 26214, 19660, 6553, 13107, 26214, 19660, 6553, 13107, 26214, 19660, 6553, 13107, 26214},
    {1},
    {23971, 19311, 10958, 28404, 12118, 27178, 24605, 30799, 32032, 22470, 14738, 21108, 22126, 28364, 30178, 12167, 26503},
};
/* The group order L = 2^252 + 27742317777372353535851937790883648493. */
static const uint32_t L[9] = {0x5cf5d3ed, 0x5812631a, 0xa2f79cd6, 0x14def9de, 0, 0, 0, 0x10000000, 0};
static const fe_t ONE = {1}, ZERO = {0};

static void in(fe_t r, const uint8_t b[32])
{
    memset(r, 0, sizeof(fe_t));
    for (unsigned i = 0; i < 255; ++i)
        r[i / 15] |= (uint16_t)(((b[i / 8] >> (i % 8)) & 1) << (i % 15));
}

/* The canonical encoding: a carried element is below 2^255, so adding 19
 * carries out of bit 255 exactly when it is at least p. */
static void out(uint8_t b[32], const fe_t a)
{
    fe_t t;
    unsigned c = 19;
    for (unsigned i = 0; i < 17; ++i) {
        c += a[i];
        t[i] = c & 32767;
        c >>= 15;
    }
    for (unsigned i = 0; i < 17; ++i)
        t[i] = a[i] ^ ((0u - c) & (a[i] ^ t[i]));
    memset(b, 0, 32);
    for (unsigned i = 0; i < 255; ++i)
        b[i / 8] |= (uint8_t)(((t[i / 15] >> (i % 15)) & 1) << (i % 8));
}

static bool same(const fe_t a, const fe_t b)
{
    uint8_t x[32], y[32];
    out(x, a);
    out(y, b);
    return !memcmp(x, y, 32);
}

/* a^e where e has every bit from top down to 0 set except skip and skip2. */
static void power(fe_t r, const fe_t a, unsigned top, unsigned skip, unsigned skip2)
{
    fe_t t;
    memcpy(t, ONE, sizeof t);
    for (unsigned bit = top + 1; bit--;) {
        tls_fe_mul(t, t, t);
        if (bit != skip && bit != skip2)
            tls_fe_mul(t, t, a);
    }
    memcpy(r, t, sizeof t);
}

/* add-2008-hwcd-3 and dbl-2008-hwcd for a = -1. */
static void add(ed_point_t *r, const ed_point_t *p, const ed_point_t *q)
{
    fe_t a, b, c, d, e, f, g, h;
    tls_fe_sub(a, p->y, p->x);
    tls_fe_sub(h, q->y, q->x);
    tls_fe_mul(a, a, h);
    tls_fe_add(b, p->y, p->x);
    tls_fe_add(h, q->y, q->x);
    tls_fe_mul(b, b, h);
    tls_fe_mul(c, p->t, q->t);
    tls_fe_mul(c, c, D2);
    tls_fe_mul(d, p->z, q->z);
    tls_fe_add(d, d, d);
    tls_fe_sub(e, b, a);
    tls_fe_sub(f, d, c);
    tls_fe_add(g, d, c);
    tls_fe_add(h, b, a);
    tls_fe_mul(r->x, e, f);
    tls_fe_mul(r->y, g, h);
    tls_fe_mul(r->t, e, h);
    tls_fe_mul(r->z, f, g);
}

static void twice(ed_point_t *r, const ed_point_t *p)
{
    fe_t a, b, c, e, f, g, h;
    tls_fe_mul(a, p->x, p->x);
    tls_fe_mul(b, p->y, p->y);
    tls_fe_mul(c, p->z, p->z);
    tls_fe_add(c, c, c);
    tls_fe_add(h, a, b);
    tls_fe_add(e, p->x, p->y);
    tls_fe_mul(e, e, e);
    tls_fe_sub(e, h, e);
    tls_fe_sub(g, a, b);
    tls_fe_add(f, c, g);
    tls_fe_mul(r->x, e, f);
    tls_fe_mul(r->y, g, h);
    tls_fe_mul(r->t, e, h);
    tls_fe_mul(r->z, f, g);
}

static void encode(uint8_t b[32], const ed_point_t *p)
{
    fe_t inverse, x, y;
    uint8_t sign[32];
    power(inverse, p->z, 254, 4, 2); /* z^(p - 2) */
    tls_fe_mul(x, p->x, inverse);
    tls_fe_mul(y, p->y, inverse);
    out(sign, x);
    out(b, y);
    b[31] |= (uint8_t)(sign[0] << 7);
}

/* RFC 8032 section 5.1.3, refusing y >= p and the encoding of -0. */
static bool decode(ed_point_t *p, const uint8_t b[32])
{
    fe_t u, v, w, x;
    uint8_t check[32];
    unsigned sign = b[31] >> 7;
    in(p->y, b);
    out(check, p->y);
    check[31] |= (uint8_t)(sign << 7);
    if (memcmp(check, b, 32))
        return false;
    tls_fe_mul(u, p->y, p->y);
    tls_fe_mul(v, u, D);
    tls_fe_sub(u, u, ONE);
    tls_fe_add(v, v, ONE);
    /* x = u v^3 (u v^7)^((p - 5) / 8) */
    tls_fe_mul(w, v, v);
    tls_fe_mul(w, w, v);
    tls_fe_mul(x, w, w);
    tls_fe_mul(x, x, v);
    tls_fe_mul(x, x, u);
    power(x, x, 251, 1, 1);
    tls_fe_mul(x, x, w);
    tls_fe_mul(x, x, u);
    tls_fe_mul(w, x, x);
    tls_fe_mul(w, w, v);
    if (!same(w, u)) {
        tls_fe_sub(u, ZERO, u);
        if (!same(w, u))
            return false;
        tls_fe_mul(x, x, SQRT_M1);
    }
    out(check, x);
    if ((check[0] & 1) != sign) {
        static const uint8_t zero[32];
        if (!memcmp(check, zero, 32))
            return false;
        tls_fe_sub(x, ZERO, x);
    }
    memcpy(p->x, x, sizeof x);
    memcpy(p->z, ONE, sizeof ONE);
    tls_fe_mul(p->t, p->x, p->y);
    return true;
}

static void words(uint32_t *w, const uint8_t *b, unsigned n)
{
    for (unsigned i = 0; i < n; ++i)
        w[i] = b[4 * i] | (uint32_t)b[4 * i + 1] << 8 | (uint32_t)b[4 * i + 2] << 16 |
               (uint32_t)b[4 * i + 3] << 24;
}

static void bytes(uint8_t *b, const uint32_t *w, unsigned n)
{
    for (unsigned i = 0; i < 4 * n; ++i)
        b[i] = (uint8_t)(w[i / 4] >> (8 * (i % 4)));
}

/* A 512-bit little-endian number mod L, one bit at a time. */
static void reduce(uint8_t r[32], const uint8_t x[64])
{
    uint32_t a[9] = {0}, t[9];
    for (unsigned i = 512; i--;) {
        bn_add(a, a, a, 9);
        a[0] |= (x[i / 8] >> (i % 8)) & 1;
        uint32_t borrow = bn_sub(t, a, L, 9);
        bn_select(a, a, t, 0u - borrow, 9);
    }
    bytes(r, a, 8);
    vault_wipe(a, sizeof a);
    vault_wipe(t, sizeof t);
}

static bool below_l(const uint8_t s[32])
{
    uint32_t w[9] = {0}, t[9];
    words(w, s, 8);
    return bn_sub(t, w, L, 9) != 0;
}

static void challenge(uint8_t k[32], const uint8_t r[32], const uint8_t a[32], const void *m, size_t n)
{
    s3_sha512_t h;
    uint8_t digest[64];
    s3_sha512_begin(&h, false);
    s3_sha512_add(&h, r, 32);
    s3_sha512_add(&h, a, 32);
    s3_sha512_add(&h, m, n);
    s3_sha512_end(&h, digest, 64);
    reduce(k, digest);
}

static void identity(ed_point_t *p)
{
    memset(p, 0, sizeof *p);
    p->y[0] = p->z[0] = 1;
}

bool ed_verify_start(ed_verify_t *v, const uint8_t key[32], const uint8_t signature[64], const void *message,
                     size_t size)
{
    memset(v, 0, sizeof *v);
    if (!below_l(signature + 32) || !decode(&v->minus, key))
        return false;
    tls_fe_sub(v->minus.x, ZERO, v->minus.x);
    tls_fe_sub(v->minus.t, ZERO, v->minus.t);
    v->base = B;
    add(&v->both, &v->base, &v->minus);
    identity(&v->sum);
    memcpy(v->r, signature, 32);
    memcpy(v->s, signature + 32, 32);
    challenge(v->k, v->r, key, message, size);
    v->bit = 253;
    v->stage = 1;
    return true;
}

bool ed_verify_step(ed_verify_t *v, unsigned budget)
{
    while (v->stage == 1 && budget--) {
        if (!v->bit) {
            v->stage = 2;
            break;
        }
        unsigned i = --v->bit;
        unsigned s = (v->s[i / 8] >> (i % 8)) & 1, k = (v->k[i / 8] >> (i % 8)) & 1;
        twice(&v->sum, &v->sum);
        if (s || k)
            add(&v->sum, &v->sum, s && k ? &v->both : s ? &v->base : &v->minus);
    }
    return v->stage != 1;
}

bool ed_verify_result(ed_verify_t *v)
{
    uint8_t r[32];
    bool ok = v->stage == 2;
    if (ok) {
        encode(r, &v->sum);
        ok = !memcmp(r, v->r, 32);
    }
    memset(v, 0, sizeof *v);
    return ok;
}

/* ---- Signing ----
 *
 * The instructions and the addresses are the same for every key and message
 * of one size: each bit of a scalar costs one doubling and one addition, as
 * the formula of add() is complete, and a mask picks the sum. */

static void expand(const uint8_t seed[32], uint8_t h[64])
{
    s3_sha512_t s;
    s3_sha512_begin(&s, false);
    s3_sha512_add(&s, seed, 32);
    s3_sha512_end(&s, h, 64);
    vault_wipe(&s, sizeof s);
    h[0] &= 248;
    h[31] = (h[31] & 127) | 64;
}

static void pick(fe_t r, const fe_t a, unsigned mask)
{
    for (unsigned i = 0; i < 17; ++i)
        r[i] ^= mask & (r[i] ^ a[i]);
}

/* Up to budget bits of [k]B into sum, from bit 255 down. True when done. */
static bool multiply(ed_sign_t *j, const uint8_t k[32], unsigned *budget)
{
    for (; j->bit && *budget; --*budget) {
        unsigned i = --j->bit, mask = 0u - ((k[i / 8] >> (i % 8)) & 1u);
        twice(&j->sum, &j->sum);
        add(&j->more, &j->sum, &B);
        pick(j->sum.x, j->more.x, mask);
        pick(j->sum.y, j->more.y, mask);
        pick(j->sum.z, j->more.z, mask);
        pick(j->sum.t, j->more.t, mask);
    }
    return !j->bit;
}

void ed_sign_start(ed_sign_t *j, const uint8_t seed[32])
{
    expand(seed, j->h);
    identity(&j->sum);
    j->bit = 256;
    j->stage = 0;
}

bool ed_sign_step(ed_sign_t *j, const void *message, size_t size, unsigned budget)
{
    if (j->stage == 0 && multiply(j, j->h, &budget)) {
        uint8_t digest[64];
        s3_sha512_t s;
        encode(j->key, &j->sum);
        s3_sha512_begin(&s, false);
        s3_sha512_add(&s, j->h + 32, 32);
        s3_sha512_add(&s, message, size);
        s3_sha512_end(&s, digest, 64);
        reduce(j->r, digest);
        vault_wipe(&s, sizeof s);
        vault_wipe(digest, sizeof digest);
        identity(&j->sum);
        j->bit = 256;
        j->stage = 1;
    } else if (j->stage == 1 && multiply(j, j->r, &budget)) {
        j->stage = 2;
    }
    return j->stage == 2;
}

bool ed_sign_result(ed_sign_t *j, const void *message, size_t size, uint8_t key[32], uint8_t signature[64])
{
    bool ok = j->stage == 2;
    if (ok) {
        /* S = r + k a mod L */
        uint32_t k[8], a[8], r[8], product[16];
        uint8_t wide[64];
        encode(signature, &j->sum);
        challenge(wide, signature, j->key, message, size);
        words(k, wide, 8);
        words(a, j->h, 8);
        words(r, j->r, 8);
        bn_mul(product, k, 8, a, 8);
        bytes(wide, product, 16);
        reduce(signature + 32, wide);
        words(k, signature + 32, 8);
        bn_add_mod(k, k, r, L, 8);
        bytes(signature + 32, k, 8);
        memcpy(key, j->key, 32);
        vault_wipe(a, sizeof a);
        vault_wipe(r, sizeof r);
        vault_wipe(product, sizeof product);
        vault_wipe(wide, sizeof wide);
    }
    vault_wipe(j, sizeof *j);
    return ok;
}

void ed_public(const uint8_t seed[32], uint8_t key[32])
{
    ed_sign_t j;
    unsigned budget = 256;
    ed_sign_start(&j, seed);
    multiply(&j, j.h, &budget);
    encode(key, &j.sum);
    vault_wipe(&j, sizeof j);
}
