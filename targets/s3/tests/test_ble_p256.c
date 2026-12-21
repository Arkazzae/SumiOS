/* The BLE P-256 adapter against OpenSSL: public keys and shared X for
 * random scalars and points, the scalars and coordinates at the edges of
 * the ranges, damaged points, and the job form with budgets from one
 * multiply-add to the whole run. ble_p256_openssl.c is the oracle; it is
 * included here under other names so both sets link into one program. */
#include "test.h"
#include "../ble/p256.h"
#include <openssl/bn.h>
#include <openssl/ec.h>
#include <openssl/obj_mac.h>
#include <openssl/rand.h>
#include <string.h>

bool openssl_p256_public(const uint8_t secret[32], uint8_t public_key[64]);
bool openssl_p256_valid(const uint8_t public_key[64]);
bool openssl_p256_shared(const uint8_t secret[32], const uint8_t public_key[64], uint8_t x[32]);
#define ble_p256_public openssl_p256_public
#define ble_p256_valid openssl_p256_valid
#define ble_p256_shared openssl_p256_shared
#include "ble_p256_openssl.c"
#undef ble_p256_public
#undef ble_p256_valid
#undef ble_p256_shared

enum { KEYS = 500, DAMAGED = 600 };

static const uint8_t P[32] = {
    0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
};
static const uint8_t N[32] = {
    0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
    0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17, 0x9e, 0x84, 0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x51,
};
static unsigned compared;

static void fresh(void *p, size_t n)
{
    if (RAND_bytes(p, (int)n) != 1) {
        printf("RAND_bytes failed\n");
        exit(EXIT_FAILURE);
    }
}

/* Big-endian a + small, the carry ignored. */
static void add_small(uint8_t out[32], const uint8_t a[32], unsigned small)
{
    unsigned carry = small;
    for (int i = 31; i >= 0; --i) {
        carry += a[i];
        out[i] = (uint8_t)carry;
        carry >>= 8;
    }
}

/* Big-endian a + b; true on overflow past 256 bits. */
static bool add_big(uint8_t out[32], const uint8_t a[32], const uint8_t b[32])
{
    unsigned carry = 0;
    for (int i = 31; i >= 0; --i) {
        carry += (unsigned)a[i] + b[i];
        out[i] = (uint8_t)carry;
        carry >>= 8;
    }
    return carry != 0;
}

/* Both sides agree on a public key, including whether there is one. */
static void same_public(const uint8_t secret[32])
{
    uint8_t mine[64], theirs[64];
    memset(mine, 0, sizeof mine);
    memset(theirs, 0, sizeof theirs);
    bool a = ble_p256_public(secret, mine), b = openssl_p256_public(secret, theirs);
    CHECK(a == b);
    CHECK(!a || !memcmp(mine, theirs, 64));
    ++compared;
}

static void same_shared(const uint8_t secret[32], const uint8_t key[64])
{
    uint8_t mine[32], theirs[32];
    memset(mine, 0, sizeof mine);
    memset(theirs, 0, sizeof theirs);
    CHECK(ble_p256_valid(key) == openssl_p256_valid(key));
    bool a = ble_p256_shared(secret, key, mine), b = openssl_p256_shared(secret, key, theirs);
    CHECK(a == b);
    CHECK(!a || !memcmp(mine, theirs, 32));
    ++compared;
}

static void random_key(uint8_t secret[32], uint8_t key[64])
{
    do
        fresh(secret, 32);
    while (!openssl_p256_public(secret, key));
}

static void random_scalars(void)
{
    for (unsigned i = 0; i < KEYS; ++i) {
        uint8_t secret[32], other[32], key[64];
        fresh(secret, 32);
        same_public(secret);
        random_key(other, key);
        same_shared(secret, key);
    }
    /* Short scalars run through the same ladder. */
    for (unsigned bits = 1; bits <= 256; bits += 17) {
        uint8_t secret[32] = {0};
        fresh(secret + 32 - (bits + 7) / 8, (bits + 7) / 8);
        same_public(secret);
    }
}

static void edge_scalars(void)
{
    uint8_t s[32], key[64], other[32];
    random_key(other, key);
    memset(s, 0, 32);
    same_public(s); /* zero */
    same_shared(s, key);
    for (unsigned small = 1; small <= 3; ++small) {
        memset(s, 0, 32);
        s[31] = (uint8_t)small;
        same_public(s);
        same_shared(s, key);
    }
    /* n - 1, n, n + 1 and all ones. */
    for (int delta = -1; delta <= 1; ++delta) {
        uint8_t minus_one[32];
        memcpy(minus_one, N, 32);
        minus_one[31] = (uint8_t)(minus_one[31] - 1);
        if (delta < 0)
            memcpy(s, minus_one, 32);
        else
            add_small(s, N, (unsigned)delta);
        same_public(s);
        same_shared(s, key);
        bool expected = delta < 0;
        uint8_t out[64];
        CHECK(ble_p256_public(s, out) == expected);
    }
    memset(s, 0xff, 32);
    same_public(s);
    same_shared(s, key);
    CHECK(!ble_p256_public(s, key));
}

/* A valid point whose X is small, from OpenSSL's decompression. */
static bool small_point(unsigned x, uint8_t key[64])
{
    EC_GROUP *g = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
    EC_POINT *q = EC_POINT_new(g);
    BIGNUM *bx = BN_new(), *ax = BN_new(), *ay = BN_new();
    BN_set_word(bx, x);
    bool ok = EC_POINT_set_compressed_coordinates(g, q, bx, 0, NULL) == 1 &&
              EC_POINT_get_affine_coordinates(g, q, ax, ay, NULL) == 1 &&
              BN_bn2binpad(ax, key, 32) == 32 && BN_bn2binpad(ay, key + 32, 32) == 32;
    BN_free(bx);
    BN_free(ax);
    BN_free(ay);
    EC_POINT_free(q);
    EC_GROUP_free(g);
    return ok;
}

static void edge_points(void)
{
    uint8_t secret[32], mine[64], key[64];
    random_key(secret, mine);
    /* Coordinates equal to p, and a valid point with p added to X or Y:
     * the same point modulo p, refused because it is not reduced. */
    unsigned found = 0;
    for (unsigned x = 0; x < 64 && found < 8; ++x) {
        if (!small_point(x, key))
            continue;
        ++found;
        CHECK(ble_p256_valid(key));
        same_shared(secret, key);
        uint8_t bad[64];
        memcpy(bad, key, 64);
        CHECK(!add_big(bad, key, P));
        CHECK(!ble_p256_valid(bad));
        same_shared(secret, bad);
        memcpy(bad, key, 64);
        if (!add_big(bad + 32, key + 32, P)) {
            CHECK(!ble_p256_valid(bad));
            same_shared(secret, bad);
        }
        /* -Q = (x, p - y) is valid. */
        memcpy(bad, key, 32);
        uint8_t negated[32];
        for (int i = 31, borrow = 0; i >= 0; --i) {
            int d = P[i] - key[32 + i] - borrow;
            borrow = d < 0;
            negated[i] = (uint8_t)d;
        }
        memcpy(bad + 32, negated, 32);
        CHECK(ble_p256_valid(bad));
        same_shared(secret, bad);
    }
    CHECK(found == 8);
    memset(key, 0, 64);
    same_shared(secret, key); /* (0, 0): the identity has no affine form. */
    memcpy(key, P, 32);
    memcpy(key + 32, P, 32);
    same_shared(secret, key);
    memset(key, 0xff, 64);
    same_shared(secret, key);
    /* Our own key and the generator itself. */
    same_shared(secret, mine);
    uint8_t one[32] = {0}, g[64];
    one[31] = 1;
    CHECK(ble_p256_public(one, g));
    same_shared(secret, g);
}

/* Random bytes and keys with bits flipped or octets changed. */
static void damaged(void)
{
    uint8_t secret[32], other[32], key[64];
    random_key(secret, key);
    unsigned valid = 0;
    for (unsigned i = 0; i < DAMAGED; ++i) {
        uint8_t bad[64];
        random_key(other, bad);
        switch (i % 4) {
        case 0:
            fresh(bad, 64);
            break;
        case 1: {
            unsigned bit;
            fresh(&bit, sizeof bit);
            bad[bit % 64] ^= (uint8_t)(1u << (bit / 64 % 8));
            break;
        }
        case 2: {
            uint8_t at;
            fresh(&at, 1);
            bad[at % 64] = (uint8_t)~bad[at % 64];
            break;
        }
        default:
            break; /* Undamaged. */
        }
        bool v = ble_p256_valid(bad);
        CHECK(v == openssl_p256_valid(bad));
        valid += v;
        /* A shared X for every fourth damaged key keeps the run short. */
        if (i % 4 == 3 || (i % 8) == 1)
            same_shared(secret, bad);
    }
    CHECK(valid >= DAMAGED / 4);
    printf("ble p256: %u of %u damaged or random keys valid\n", valid, DAMAGED);
}

static bool all_zero(const void *p, size_t n)
{
    const uint8_t *b = p;
    while (n--)
        if (*b++)
            return false;
    return true;
}

/* The job form gives the same values at any budget and keeps nothing. */
static void jobs(void)
{
    static const unsigned budgets[] = {0, 1, 100, 3328, 3329, 40000, 200000, 1u << 30};
    uint8_t secret[32], other[32], key[64], want_public[64], want_x[32];
    random_key(secret, want_public);
    random_key(other, key);
    CHECK(openssl_p256_shared(secret, key, want_x));
    ble_p256_job_t j;
    memset(&j, 0, sizeof j);
    CHECK(ble_p256_step(&j, 100));
    uint8_t out[64];
    CHECK(!ble_p256_result(&j, out));
    for (unsigned b = 0; b < sizeof budgets / sizeof budgets[0]; ++b) {
        unsigned steps = 0;
        CHECK(ble_p256_public_start(&j, secret));
        while (!ble_p256_step(&j, budgets[b]))
            ++steps;
        memset(out, 0, sizeof out);
        CHECK(ble_p256_result(&j, out) && !memcmp(out, want_public, 64));
        CHECK(all_zero(&j, sizeof j));
        /* A budget below one ladder bit still moves one bit per call. */
        if (budgets[b] <= 3328)
            CHECK(steps >= 256);
        steps = 0;
        CHECK(ble_p256_shared_start(&j, secret, key));
        while (!ble_p256_step(&j, budgets[b]))
            ++steps;
        memset(out, 0, sizeof out);
        CHECK(ble_p256_result(&j, out) && !memcmp(out, want_x, 32) && all_zero(out + 32, 32));
        CHECK(all_zero(&j, sizeof j));
        ++compared;
    }
    /* Refused starts leave a cleared job, and a cleared job is finished. */
    uint8_t zero[32] = {0}, bad[64];
    memcpy(bad, key, 64);
    bad[63] ^= 1;
    memset(&j, 0x5a, sizeof j);
    CHECK(!ble_p256_public_start(&j, zero) && all_zero(&j, sizeof j));
    memset(&j, 0x5a, sizeof j);
    CHECK(!ble_p256_shared_start(&j, secret, bad) && all_zero(&j, sizeof j));
    memset(&j, 0x5a, sizeof j);
    CHECK(!ble_p256_shared_start(&j, N, key) && all_zero(&j, sizeof j));
    CHECK(ble_p256_step(&j, 1) && !ble_p256_result(&j, out));
    /* A job cleared halfway gives no result. */
    CHECK(ble_p256_shared_start(&j, secret, key));
    CHECK(!ble_p256_step(&j, 40000));
    ble_p256_clear(&j);
    CHECK(all_zero(&j, sizeof j) && ble_p256_step(&j, 1) && !ble_p256_result(&j, out));
    /* Asking for the result before the end fails and clears. */
    CHECK(ble_p256_public_start(&j, secret));
    CHECK(!ble_p256_step(&j, 40000));
    CHECK(!ble_p256_result(&j, out) && all_zero(&j, sizeof j));
}

int main(void)
{
    random_scalars();
    edge_scalars();
    edge_points();
    damaged();
    jobs();
    printf("ble p256: %u comparisons with OpenSSL\n", compared);
    TEST_END();
}
