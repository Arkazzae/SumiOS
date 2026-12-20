/* Independent host-only check of the TLS primitives against OpenSSL.
 * Every key is made fresh for the run. No private keys in the build. */
#include "test.h"
#include "../tls/client.c"
#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>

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

static bool ladder(const uint8_t key[32], const uint8_t point[32], uint8_t out[32])
{
    tls_ladder_t job;
    tls_x_start(&job, key, point);
    unsigned rounds = 0;
    while (!tls_x_step(&job, 7))
        ++rounds;
    CHECK_EQ(rounds, 510 / 7);
    return tls_x_finish(&job, out);
}

static void agreement(void)
{
    uint8_t key[32], peer_key[32], pub[32], expected[32], shared[32];
    fresh(key, 32);
    fresh(peer_key, 32);
    EVP_PKEY *own = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, key, 32);
    EVP_PKEY *peer = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, peer_key, 32);
    REQUIRE(own && peer);
    size_t size = 32;
    REQUIRE(EVP_PKEY_get_raw_public_key(peer, pub, &size) == 1 && size == 32);
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(own, NULL);
    REQUIRE(ctx && EVP_PKEY_derive_init(ctx) == 1 && EVP_PKEY_derive_set_peer(ctx, peer) == 1);
    REQUIRE(EVP_PKEY_derive(ctx, expected, &size) == 1 && size == 32);
    CHECK(ladder(key, pub, shared));
    CHECK(!memcmp(expected, shared, 32));
    /* The public key from the base point matches as well. */
    size = 32;
    REQUIRE(EVP_PKEY_get_raw_public_key(own, expected, &size) == 1);
    CHECK(ladder(key, (const uint8_t[32]){9}, shared));
    CHECK(!memcmp(expected, shared, 32));
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(peer);
    EVP_PKEY_free(own);
}

static void small_order(void)
{
    /* RFC 7748: a peer value of small order gives the all-zero secret. */
    uint8_t key[32], out[32], point[32] = {0};
    fresh(key, 32);
    CHECK(!ladder(key, point, out));
    point[0] = 1;
    CHECK(!ladder(key, point, out));
    /* p itself, not reduced by the sender, is the point zero too. */
    memset(point, 255, 32);
    point[0] = 0xed;
    point[31] = 0x7f;
    CHECK(!ladder(key, point, out));
}

static void aead(size_t size)
{
    static uint8_t plain[16385], data[16385], expected[16385];
    uint8_t key[32], iv[12], header[5], tag[16], auth[16];
    fresh(key, 32);
    fresh(iv, 12);
    fresh(header, 5);
    fresh(plain, size + 1);
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int n = 0;
    REQUIRE(ctx && EVP_EncryptInit_ex(ctx, EVP_chacha20_poly1305(), NULL, key, iv));
    REQUIRE(EVP_EncryptUpdate(ctx, NULL, &n, header, 5));
    REQUIRE(EVP_EncryptUpdate(ctx, expected, &n, plain, (int)size) && n == (int)size);
    REQUIRE(EVP_EncryptFinal_ex(ctx, expected + n, &n) && !n);
    REQUIRE(EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, auth));
    EVP_CIPHER_CTX_free(ctx);
    memcpy(data, plain, size);
    tls_chacha_seal(key, iv, header, data, size, tag);
    CHECK(!memcmp(expected, data, size) && !memcmp(tag, auth, 16));
    /* A changed header, tag or text leaves the ciphertext as it was. */
    header[3] ^= 128;
    CHECK(!tls_chacha_open(key, iv, header, data, size, tag) && !memcmp(data, expected, size));
    header[3] ^= 128;
    tag[15] ^= 1;
    CHECK(!tls_chacha_open(key, iv, header, data, size, tag) && !memcmp(data, expected, size));
    tag[15] ^= 1;
    if (size) {
        data[size / 2] ^= 4;
        CHECK(!tls_chacha_open(key, iv, header, data, size, tag));
        data[size / 2] ^= 4;
    }
    CHECK(tls_chacha_open(key, iv, header, data, size, tag) && !memcmp(data, plain, size));
}

static void hmac(void)
{
    uint8_t key[32], text[200], mine[32], theirs[32];
    for (size_t size = 0; size <= sizeof text; size += 13) {
        fresh(key, 32);
        fresh(text, sizeof text);
        unsigned n = 0;
        REQUIRE(HMAC(EVP_sha256(), key, 32, text, size, theirs, &n) && n == 32);
        tls_hmac(key, text, size, mine);
        CHECK(!memcmp(mine, theirs, 32));
    }
}

/* HKDF-Expand-Label from RFC 8446 section 7.1, through OpenSSL's TLS13-KDF. */
static void label(const char *name, bool context, unsigned size)
{
    uint8_t secret[32], hash[32], mine[32], theirs[32];
    fresh(secret, 32);
    fresh(hash, 32);
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "TLS13-KDF", NULL);
    EVP_KDF_CTX *ctx = kdf ? EVP_KDF_CTX_new(kdf) : NULL;
    REQUIRE(ctx);
    int mode = EVP_KDF_HKDF_MODE_EXPAND_ONLY;
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_int(OSSL_KDF_PARAM_MODE, &mode),
        OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, "SHA256", 0),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, secret, 32),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PREFIX, "tls13 ", 6),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_LABEL, (void *)name, strlen(name)),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_DATA, hash, context ? 32 : 0),
        OSSL_PARAM_construct_end(),
    };
    REQUIRE(EVP_KDF_derive(ctx, theirs, size, params) == 1);
    expand(secret, name, context ? hash : NULL, mine, size);
    CHECK(!memcmp(mine, theirs, size));
    EVP_KDF_CTX_free(ctx);
    EVP_KDF_free(kdf);
}

static void modulus(EVP_PKEY *key, tls_rsa_t *out)
{
    BIGNUM *n = NULL;
    REQUIRE(EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_RSA_N, &n));
    REQUIRE(BN_bn2binpad(n, out->n, TLS_MODULUS) == TLS_MODULUS);
    BN_free(n);
}

/* salt < 0 signs with PKCS#1 v1.5, otherwise with PSS and that salt length. */
static size_t sign(EVP_PKEY *key, int salt, const uint8_t *text, size_t size, uint8_t *out)
{
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    EVP_PKEY_CTX *ctx = NULL;
    size_t n = TLS_MODULUS;
    REQUIRE(md && EVP_DigestSignInit(md, &ctx, EVP_sha256(), NULL, key) == 1);
    if (salt >= 0 || salt == RSA_PSS_SALTLEN_MAX) {
        REQUIRE(EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_PSS_PADDING) == 1);
        REQUIRE(EVP_PKEY_CTX_set_rsa_pss_saltlen(ctx, salt) == 1);
        REQUIRE(EVP_PKEY_CTX_set_rsa_mgf1_md(ctx, EVP_sha256()) == 1);
    }
    REQUIRE(EVP_DigestSign(md, out, &n, text, size) == 1);
    EVP_MD_CTX_free(md);
    return n;
}

static void signatures(void)
{
    EVP_PKEY *key = EVP_RSA_gen(2048);
    REQUIRE(key);
    tls_rsa_t pub;
    modulus(key, &pub);
    uint8_t text[100], hash[32], sig[TLS_MODULUS];
    fresh(text, sizeof text);
    tls_hash(text, sizeof text, hash);

    REQUIRE(sign(key, -1, text, sizeof text, sig) == TLS_MODULUS);
    CHECK(tls_rsa_check(&pub, false, hash, sig));
    CHECK(!tls_rsa_check(&pub, true, hash, sig));
    for (unsigned i = 0; i < TLS_MODULUS; i += 37) {
        sig[i] ^= 1;
        CHECK(!tls_rsa_check(&pub, false, hash, sig));
        sig[i] ^= 1;
    }
    hash[31] ^= 128;
    CHECK(!tls_rsa_check(&pub, false, hash, sig));
    hash[31] ^= 128;

    REQUIRE(sign(key, 32, text, sizeof text, sig) == TLS_MODULUS);
    CHECK(tls_rsa_check(&pub, true, hash, sig));
    CHECK(!tls_rsa_check(&pub, false, hash, sig));
    for (unsigned i = 0; i < TLS_MODULUS; i += 29) {
        sig[i] ^= 64;
        CHECK(!tls_rsa_check(&pub, true, hash, sig));
        sig[i] ^= 64;
    }
    hash[0] ^= 1;
    CHECK(!tls_rsa_check(&pub, true, hash, sig));
    hash[0] ^= 1;
    /* RFC 8446 section 4.2.3 fixes the salt to the hash length. */
    static const int salts[] = {0, 20, 31, 33, RSA_PSS_SALTLEN_MAX};
    for (unsigned i = 0; i < sizeof salts / sizeof *salts; ++i) {
        REQUIRE(sign(key, salts[i], text, sizeof text, sig) == TLS_MODULUS);
        CHECK(!tls_rsa_check(&pub, true, hash, sig));
    }
    /* Out of range and trivial signatures. */
    CHECK(!tls_rsa_check(&pub, false, hash, pub.n));
    memset(sig, 255, sizeof sig);
    CHECK(!tls_rsa_check(&pub, true, hash, sig));
    memset(sig, 0, sizeof sig);
    CHECK(!tls_rsa_check(&pub, true, hash, sig));
    sig[TLS_MODULUS - 1] = 1;
    CHECK(!tls_rsa_check(&pub, false, hash, sig));
    /* An even modulus is never a key. */
    REQUIRE(sign(key, 32, text, sizeof text, sig) == TLS_MODULUS);
    pub.n[TLS_MODULUS - 1] ^= 1;
    CHECK(!tls_rsa_check(&pub, true, hash, sig));
    EVP_PKEY_free(key);

    /* A shorter key does not pass as a 2048-bit one, even when padded. */
    key = EVP_RSA_gen(2040);
    REQUIRE(key);
    modulus(key, &pub);
    CHECK(!pub.n[0]);
    sig[0] = 0;
    REQUIRE(sign(key, -1, text, sizeof text, sig + 1) == TLS_MODULUS - 1);
    CHECK(!tls_rsa_check(&pub, false, hash, sig));
    EVP_PKEY_free(key);
}

int main(void)
{
    for (int i = 0; i < 16; ++i)
        agreement();
    small_order();
    for (size_t i = 0; i < 160; ++i) {
        aead(i);
        aead(16384 - i);
    }
    hmac();
    static const char *const labels[] = {"key", "iv", "finished", "derived", "c hs traffic",
                                         "s hs traffic", "c ap traffic", "s ap traffic"};
    for (unsigned i = 0; i < sizeof labels / sizeof *labels; ++i) {
        label(labels[i], false, 32);
        label(labels[i], true, 32);
        label(labels[i], false, 12);
    }
    for (int i = 0; i < 4; ++i)
        signatures();
    if (!test_failures)
        puts("Native X25519, ChaCha20-Poly1305, HKDF and RSA match OpenSSL");
    TEST_END();
}
