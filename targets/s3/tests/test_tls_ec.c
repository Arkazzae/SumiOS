/* P-256 and P-384 against OpenSSL with fresh keys: public keys, ECDH,
 * ECDSA verification and signing, and the complete addition law. */
#include "test.h"
#include "../crypto/bn.h"
#include "../crypto/ec.h"
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <string.h>

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

static void fresh(void *p, size_t n)
{
    REQUIRE(RAND_bytes(p, (int)n) == 1);
}

static unsigned run(ec_job_t *j, unsigned budget)
{
    unsigned calls = 1;
    while (!ec_step(j, budget))
        ++calls;
    return calls;
}

static EVP_PKEY *make(const char *name, uint8_t *priv, size_t size, uint8_t *pub)
{
    EVP_PKEY *key = EVP_PKEY_Q_keygen(NULL, NULL, "EC", name);
    REQUIRE(key);
    BIGNUM *d = NULL;
    REQUIRE(EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_PRIV_KEY, &d));
    REQUIRE(BN_bn2binpad(d, priv, (int)size) == (int)size);
    BN_free(d);
    size_t n = 0;
    REQUIRE(EVP_PKEY_get_octet_string_param(key, OSSL_PKEY_PARAM_PUB_KEY, pub, 1 + 2 * size, &n));
    REQUIRE(n == 1 + 2 * size && pub[0] == 4);
    return key;
}

static void curve(const ec_curve_t *c, const char *name, const EVP_MD *md)
{
    size_t size = ec_size(c);
    uint8_t priv[EC_BYTES], pub[1 + 2 * EC_BYTES], mine[1 + 2 * EC_BYTES];
    uint8_t peer_priv[EC_BYTES], peer_pub[1 + 2 * EC_BYTES];
    EVP_PKEY *key = make(name, priv, size, pub), *peer = make(name, peer_priv, size, peer_pub);
    ec_job_t job;

    /* Public key from the private scalar. */
    CHECK(ec_scalar_ok(c, priv));
    ec_mul_start(&job, c, priv, NULL);
    unsigned calls = run(&job, 1);
    CHECK_EQ(calls, 32 * size / 4 * 2 + 1);
    CHECK(ec_mul_result(&job, mine) && !memcmp(mine, pub, 1 + 2 * size));

    /* ECDH both ways agrees with OpenSSL. */
    ec_point_t q;
    REQUIRE(ec_point_read(c, &q, peer_pub, 1 + 2 * size));
    ec_mul_start(&job, c, priv, &q);
    run(&job, 500);
    CHECK(ec_mul_result(&job, mine));
    uint8_t secret[EC_BYTES];
    size_t n = sizeof secret;
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(key, NULL);
    REQUIRE(ctx && EVP_PKEY_derive_init(ctx) == 1 && EVP_PKEY_derive_set_peer(ctx, peer) == 1);
    REQUIRE(EVP_PKEY_derive(ctx, secret, &n) == 1 && n == size);
    EVP_PKEY_CTX_free(ctx);
    CHECK(!memcmp(mine + 1, secret, size));

    /* OpenSSL signatures verify; changed ones do not. */
    uint8_t hash[64], sig[160], r[EC_BYTES], s[EC_BYTES];
    size_t hash_size = EVP_MD_get_size(md);
    fresh(hash, sizeof hash);
    ec_point_t own;
    REQUIRE(ec_point_read(c, &own, pub, 1 + 2 * size));
    for (unsigned round = 0; round < 4; ++round) {
        ctx = EVP_PKEY_CTX_new(key, NULL);
        size_t sig_size = sizeof sig;
        REQUIRE(ctx && EVP_PKEY_sign_init(ctx) == 1);
        REQUIRE(EVP_PKEY_sign(ctx, sig, &sig_size, hash, hash_size) == 1);
        EVP_PKEY_CTX_free(ctx);
        const uint8_t *p = sig;
        ECDSA_SIG *parsed = d2i_ECDSA_SIG(NULL, &p, (long)sig_size);
        REQUIRE(parsed);
        REQUIRE(BN_bn2binpad(ECDSA_SIG_get0_r(parsed), r, (int)size) == (int)size);
        REQUIRE(BN_bn2binpad(ECDSA_SIG_get0_s(parsed), s, (int)size) == (int)size);
        ECDSA_SIG_free(parsed);
        CHECK(ec_verify_start(&job, c, &own, hash, hash_size, r, s));
        run(&job, 300);
        CHECK(ec_verify_result(&job));
        r[round] ^= 1;
        CHECK(ec_verify_start(&job, c, &own, hash, hash_size, r, s));
        run(&job, 300);
        CHECK(!ec_verify_result(&job));
        r[round] ^= 1;
        hash[round] ^= 0x80;
        CHECK(ec_verify_start(&job, c, &own, hash, hash_size, r, s));
        run(&job, 300);
        CHECK(!ec_verify_result(&job));
        hash[round] ^= 0x80;
        ec_point_t other;
        REQUIRE(ec_point_read(c, &other, peer_pub, 1 + 2 * size));
        CHECK(ec_verify_start(&job, c, &other, hash, hash_size, r, s));
        run(&job, 300);
        CHECK(!ec_verify_result(&job));
    }
    /* r and s must lie in [1, n - 1]. */
    memset(r, 0, size);
    CHECK(!ec_verify_start(&job, c, &own, hash, hash_size, r, s));
    memset(r, 0xff, size);
    CHECK(!ec_verify_start(&job, c, &own, hash, hash_size, r, s));

    /* Our signatures verify in OpenSSL. */
    for (unsigned round = 0; round < 4; ++round) {
        uint8_t k[EC_BYTES];
        do
            fresh(k, size);
        while (!ec_scalar_ok(c, k));
        CHECK(ec_sign_start(&job, c, priv, k, hash, hash_size));
        run(&job, 1000);
        REQUIRE(ec_sign_result(&job, r, s));
        ECDSA_SIG *made = ECDSA_SIG_new();
        REQUIRE(made && ECDSA_SIG_set0(made, BN_bin2bn(r, (int)size, NULL), BN_bin2bn(s, (int)size, NULL)));
        uint8_t *out = sig;
        int sig_size = i2d_ECDSA_SIG(made, &out);
        ECDSA_SIG_free(made);
        ctx = EVP_PKEY_CTX_new(key, NULL);
        REQUIRE(ctx && EVP_PKEY_verify_init(ctx) == 1);
        CHECK_EQ(EVP_PKEY_verify(ctx, sig, sig_size, hash, hash_size), 1);
        EVP_PKEY_CTX_free(ctx);
        CHECK(ec_verify_start(&job, c, &own, hash, hash_size, r, s));
        run(&job, 300);
        CHECK(ec_verify_result(&job));
    }

    /* Points off the curve, out of range or compressed are refused. */
    memcpy(mine, pub, 1 + 2 * size);
    mine[2 * size] ^= 1;
    CHECK(!ec_point_read(c, &q, mine, 1 + 2 * size));
    mine[2 * size] ^= 1;
    mine[0] = 2;
    CHECK(!ec_point_read(c, &q, mine, 1 + size));
    CHECK(!ec_point_read(c, &q, mine, 1 + 2 * size));
    memset(mine + 1, 0xff, size);
    mine[0] = 4;
    CHECK(!ec_point_read(c, &q, mine, 1 + 2 * size));
    CHECK(!ec_point_read(c, &q, pub, 2 * size));

    /* The addition law covers doubling, the identity and inverses. */
    ec_point_t a, sum, twice, zero;
    memset(&zero, 0, sizeof zero);
    REQUIRE(ec_point_read(c, &a, pub, 1 + 2 * size));
    ec_add(c, &sum, &a, &a);
    uint8_t two[EC_BYTES] = {0}, expected[1 + 2 * EC_BYTES];
    two[size - 1] = 2;
    ec_mul_start(&job, c, two, &a);
    run(&job, 100000);
    REQUIRE(ec_mul_result(&job, expected));
    CHECK(ec_point_write(c, &sum, mine) && !memcmp(mine, expected, 1 + 2 * size));
    REQUIRE(ec_point_read(c, &twice, expected, 1 + 2 * size));
    memcpy(zero.y, a.y, sizeof a.y); /* any Y with Z = 0 is the identity */
    ec_add(c, &sum, &a, &zero);
    CHECK(ec_point_write(c, &sum, mine) && !memcmp(mine, pub, 1 + 2 * size));
    ec_add(c, &sum, &zero, &zero);
    CHECK(!ec_point_write(c, &sum, mine));
    /* -A has y = p - y. */
    memcpy(mine, pub, 1 + 2 * size);
    {
        uint32_t y[EC_WORDS], p[EC_WORDS] = {0}, neg[EC_WORDS];
        static const uint8_t p256[] = {0xff,0xff,0xff,0xff,0,0,0,1,0,0,0,0,0,0,0,0,0,0,0,0,0xff,0xff,0xff,0xff,
                                       0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff};
        static const uint8_t p384[] = {0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,
                                       0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xff,0xfe,
                                       0xff,0xff,0xff,0xff,0,0,0,0,0,0,0,0,0xff,0xff,0xff,0xff};
        unsigned words = size / 4;
        REQUIRE(bn_read(p, words, size == 32 ? p256 : p384, size));
        REQUIRE(bn_read(y, words, pub + 1 + size, size));
        bn_sub(neg, p, y, words);
        bn_write(mine + 1 + size, size, neg, words);
    }
    ec_point_t minus;
    REQUIRE(ec_point_read(c, &minus, mine, 1 + 2 * size));
    ec_add(c, &sum, &a, &minus);
    CHECK(!ec_point_write(c, &sum, mine));
    ec_add(c, &sum, &twice, &minus);
    CHECK(ec_point_write(c, &sum, mine) && !memcmp(mine, pub, 1 + 2 * size));
    EVP_PKEY_free(key);
    EVP_PKEY_free(peer);
}

int main(void)
{
    for (int i = 0; i < 4; ++i) {
        curve(&ec_p256, "P-256", EVP_sha256());
        curve(&ec_p384, "P-384", EVP_sha384());
        curve(&ec_p256, "P-256", EVP_sha512());
        curve(&ec_p384, "P-384", EVP_sha256());
    }
    if (!test_failures)
        puts("P-256 and P-384 match OpenSSL");
    TEST_END();
}
