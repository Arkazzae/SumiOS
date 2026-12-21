/* Independent host-only check of the TLS primitives against OpenSSL.
 * Every key is made fresh for the run. No private keys in the build. */
#include "test.h"
#include "../tls/crypto.h"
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
    if (n)
        REQUIRE(RAND_bytes(p, (int)n) == 1);
}

static const EVP_MD *md_of(unsigned size)
{
    return size == 32 ? EVP_sha256() : size == 48 ? EVP_sha384() : EVP_sha512();
}

static void digests(void)
{
    static uint8_t text[3000];
    fresh(text, sizeof text);
    static const unsigned sizes[] = {32, 48, 64};
    for (unsigned s = 0; s < 3; ++s) {
        for (size_t n = 0; n <= sizeof text; n += n < 300 ? 1 : 337) {
            uint8_t mine[64], theirs[64];
            unsigned got = 0;
            REQUIRE(EVP_Digest(text, n, theirs, &got, md_of(sizes[s]), NULL) && got == sizes[s]);
            tls_hash(sizes[s], text, n, mine);
            CHECK(!memcmp(mine, theirs, got));
            /* The same in uneven pieces. */
            tls_digest_t d;
            tls_digest_begin(&d, sizes[s]);
            for (size_t at = 0; at < n;) {
                size_t m = (at * 7 + 3) % 131 + 1;
                if (m > n - at)
                    m = n - at;
                tls_digest_add(&d, text + at, m);
                at += m;
            }
            tls_digest_peek(&d, mine);
            CHECK(!memcmp(mine, theirs, got));
            tls_digest_end(&d, mine);
            CHECK(!memcmp(mine, theirs, got));
        }
        /* HMAC with keys shorter and longer than a block. */
        for (size_t key = 0; key <= 200; key += 25) {
            uint8_t mine[64], theirs[64];
            unsigned got = 0;
            REQUIRE(HMAC(md_of(sizes[s]), text + 1000, (int)key, text, 777, theirs, &got));
            tls_hmac(sizes[s], text + 1000, key, text, 777, mine);
            CHECK(got == sizes[s] && !memcmp(mine, theirs, got));
        }
    }
}

/* HKDF-Expand-Label from RFC 8446 section 7.1, through OpenSSL's TLS13-KDF. */
static void label(unsigned size, const char *name, bool context, unsigned out)
{
    uint8_t secret[64], hash[64], mine[64], theirs[64];
    fresh(secret, size);
    fresh(hash, size);
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "TLS13-KDF", NULL);
    EVP_KDF_CTX *ctx = kdf ? EVP_KDF_CTX_new(kdf) : NULL;
    REQUIRE(ctx);
    int mode = EVP_KDF_HKDF_MODE_EXPAND_ONLY;
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_int(OSSL_KDF_PARAM_MODE, &mode),
        OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, size == 32 ? "SHA256" : "SHA384", 0),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, secret, size),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PREFIX, "tls13 ", 6),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_LABEL, (void *)name, strlen(name)),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_DATA, hash, context ? size : 0),
        OSSL_PARAM_construct_end(),
    };
    REQUIRE(EVP_KDF_derive(ctx, theirs, out, params) == 1);
    tls_expand_label(size, secret, name, hash, context ? size : 0, mine, out);
    CHECK(!memcmp(mine, theirs, out));
    EVP_KDF_CTX_free(ctx);
    EVP_KDF_free(kdf);
}

static void extract(unsigned size)
{
    uint8_t salt[64], key[64], mine[64], theirs[64];
    fresh(salt, size);
    fresh(key, size);
    unsigned got = 0;
    REQUIRE(HMAC(md_of(size), salt, (int)size, key, size, theirs, &got));
    tls_extract(size, salt, key, size, mine);
    CHECK(!memcmp(mine, theirs, size));
    static const uint8_t zeros[64];
    REQUIRE(HMAC(md_of(size), zeros, (int)size, zeros, size, theirs, &got));
    tls_extract(size, NULL, NULL, 0, mine);
    CHECK(!memcmp(mine, theirs, size));
}

/* The TLS 1.2 PRF, RFC 5246 section 5, through OpenSSL's TLS1-PRF. */
static void prf(unsigned size, size_t out)
{
    uint8_t secret[48], a[32], b[32], mine[200], theirs[200], seed[64 + 13];
    fresh(secret, sizeof secret);
    fresh(a, sizeof a);
    fresh(b, sizeof b);
    memcpy(seed, "key expansion", 13);
    memcpy(seed + 13, a, 32);
    memcpy(seed + 45, b, 32);
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "TLS1-PRF", NULL);
    EVP_KDF_CTX *ctx = kdf ? EVP_KDF_CTX_new(kdf) : NULL;
    REQUIRE(ctx);
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, size == 32 ? "SHA256" : "SHA384", 0),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SECRET, secret, sizeof secret),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SEED, seed, sizeof seed),
        OSSL_PARAM_construct_end(),
    };
    REQUIRE(EVP_KDF_derive(ctx, theirs, out, params) == 1);
    tls_prf(size, secret, sizeof secret, "key expansion", a, 32, b, 32, mine, out);
    CHECK(!memcmp(mine, theirs, out));
    EVP_KDF_CTX_free(ctx);
    EVP_KDF_free(kdf);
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
    memset(point, 255, 32);
    point[0] = 0xed;
    point[31] = 0x7f;
    CHECK(!ladder(key, point, out));
}

static void aead(unsigned cipher, size_t size, size_t aad_size)
{
    static uint8_t plain[16385], data[16385], expected[16385];
    uint8_t key[32], iv[12], aad[13], tag[16], auth[16];
    fresh(key, 32);
    fresh(iv, 12);
    fresh(aad, aad_size);
    fresh(plain, size + 1);
    const EVP_CIPHER *kind = cipher == TLS_CHACHA ? EVP_chacha20_poly1305() :
                             cipher == TLS_AES128 ? EVP_aes_128_gcm() : EVP_aes_256_gcm();
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    int n = 0;
    REQUIRE(ctx && EVP_EncryptInit_ex(ctx, kind, NULL, key, iv));
    REQUIRE(EVP_EncryptUpdate(ctx, NULL, &n, aad, (int)aad_size));
    REQUIRE(EVP_EncryptUpdate(ctx, expected, &n, plain, (int)size) && n == (int)size);
    REQUIRE(EVP_EncryptFinal_ex(ctx, expected + n, &n) && !n);
    REQUIRE(EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, auth));
    EVP_CIPHER_CTX_free(ctx);
    memcpy(data, plain, size);
    tls_seal(cipher, key, iv, aad, aad_size, data, size, tag);
    CHECK(!memcmp(expected, data, size) && !memcmp(tag, auth, 16));
    /* A changed header, tag or text leaves the ciphertext as it was. */
    aad[aad_size - 1] ^= 128;
    CHECK(!tls_open(cipher, key, iv, aad, aad_size, data, size, tag) && !memcmp(data, expected, size));
    aad[aad_size - 1] ^= 128;
    tag[15] ^= 1;
    CHECK(!tls_open(cipher, key, iv, aad, aad_size, data, size, tag) && !memcmp(data, expected, size));
    tag[15] ^= 1;
    if (size) {
        data[size / 2] ^= 4;
        CHECK(!tls_open(cipher, key, iv, aad, aad_size, data, size, tag));
        data[size / 2] ^= 4;
    }
    CHECK(tls_open(cipher, key, iv, aad, aad_size, data, size, tag) && !memcmp(data, plain, size));
}

/* RSA. */
static size_t modulus(EVP_PKEY *key, uint8_t *out)
{
    BIGNUM *n = NULL;
    REQUIRE(EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_RSA_N, &n));
    size_t size = BN_bn2bin(n, out);
    BN_free(n);
    return size;
}

/* salt < 0 signs with PKCS#1 v1.5, otherwise with PSS and that salt length. */
static size_t sign(EVP_PKEY *key, const EVP_MD *md, int salt, const uint8_t *text, size_t size, uint8_t *out)
{
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_PKEY_CTX *pctx = NULL;
    size_t n = TLS_RSA_BYTES + 8;
    REQUIRE(ctx && EVP_DigestSignInit(ctx, &pctx, md, NULL, key) == 1);
    if (salt >= 0 || salt == RSA_PSS_SALTLEN_MAX) {
        REQUIRE(EVP_PKEY_CTX_set_rsa_padding(pctx, RSA_PKCS1_PSS_PADDING) == 1);
        REQUIRE(EVP_PKEY_CTX_set_rsa_pss_saltlen(pctx, salt) == 1);
        REQUIRE(EVP_PKEY_CTX_set_rsa_mgf1_md(pctx, md) == 1);
    }
    REQUIRE(EVP_DigestSign(ctx, out, &n, text, size) == 1);
    EVP_MD_CTX_free(ctx);
    return n;
}

static unsigned calls;

static bool check(const uint8_t *n, size_t n_size, uint32_t e, const uint8_t *sig, size_t sig_size,
                  int salt, unsigned hash_size, const uint8_t *hash)
{
    tls_rsa_job_t job;
    if (!tls_rsa_start(&job, n, n_size, e, sig, sig_size))
        return false;
    calls = 1;
    while (!tls_rsa_step(&job, n, n_size, 40000))
        ++calls;
    return tls_rsa_result(&job, n, n_size, salt, hash_size, hash);
}

static EVP_PKEY *rsa_key(int bits, unsigned e)
{
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_name(NULL, "RSA", NULL);
    EVP_PKEY *key = NULL;
    BIGNUM *exponent = BN_new();
    REQUIRE(ctx && exponent && BN_set_word(exponent, e) && EVP_PKEY_keygen_init(ctx) == 1);
    REQUIRE(EVP_PKEY_CTX_set_rsa_keygen_bits(ctx, bits) == 1);
    REQUIRE(EVP_PKEY_CTX_set1_rsa_keygen_pubexp(ctx, exponent) == 1);
    REQUIRE(EVP_PKEY_keygen(ctx, &key) == 1);
    BN_free(exponent);
    EVP_PKEY_CTX_free(ctx);
    return key;
}

static void verification(int bits, unsigned e)
{
    EVP_PKEY *key = rsa_key(bits, e);
    uint8_t n[TLS_RSA_BYTES], text[100], hash[64], sig[TLS_RSA_BYTES];
    size_t size = modulus(key, n);
    CHECK_EQ(size, (size_t)bits / 8);
    fresh(text, sizeof text);
    static const unsigned hashes[] = {32, 48, 64};
    for (unsigned h = 0; h < 3; ++h) {
        unsigned hs = hashes[h];
        tls_hash(hs, text, sizeof text, hash);
        REQUIRE(sign(key, md_of(hs), -1, text, sizeof text, sig) == size);
        CHECK(check(n, size, e, sig, size, -1, hs, hash));
        CHECK(!check(n, size, e, sig, size, hs, hs, hash));
        CHECK(!check(n, size, e == 3 ? 65537 : 3, sig, size, -1, hs, hash));
        for (unsigned i = 0; i < size; i += 61) {
            sig[i] ^= 1;
            CHECK(!check(n, size, e, sig, size, -1, hs, hash));
            sig[i] ^= 1;
        }
        hash[hs - 1] ^= 128;
        CHECK(!check(n, size, e, sig, size, -1, hs, hash));
        hash[hs - 1] ^= 128;
        /* PSS with the hash length as salt, as TLS 1.3 requires, and others. */
        static const int salts[] = {0, 20, 32, 48, 64};
        for (unsigned s = 0; s < 5; ++s) {
            REQUIRE(sign(key, md_of(hs), salts[s], text, sizeof text, sig) == size);
            CHECK(check(n, size, e, sig, size, salts[s], hs, hash));
            CHECK(!check(n, size, e, sig, size, salts[s] + 1, hs, hash));
            CHECK(!check(n, size, e, sig, size, -1, hs, hash));
            sig[size / 3] ^= 64;
            CHECK(!check(n, size, e, sig, size, salts[s], hs, hash));
            sig[size / 3] ^= 64;
            hash[0] ^= 1;
            CHECK(!check(n, size, e, sig, size, salts[s], hs, hash));
            hash[0] ^= 1;
        }
    }
    /* Out of range, short and trivial signatures. */
    CHECK(!check(n, size, e, n, size, -1, 32, hash));
    CHECK(!check(n, size, e, sig, size - 1, -1, 32, hash));
    memset(sig, 0, size);
    CHECK(!check(n, size, e, sig, size, 32, 32, hash));
    sig[size - 1] = 1;
    CHECK(!check(n, size, e, sig, size, -1, 32, hash));
    /* An even modulus or a leading zero byte is never a key. */
    REQUIRE(sign(key, EVP_sha256(), 32, text, sizeof text, sig) == size);
    tls_hash(32, text, sizeof text, hash);
    CHECK(check(n, size, e, sig, size, 32, 32, hash));
    n[size - 1] ^= 1;
    CHECK(!check(n, size, e, sig, size, 32, 32, hash));
    n[size - 1] ^= 1;
    uint8_t padded[TLS_RSA_BYTES + 1] = {0};
    memcpy(padded + 1, n, size);
    CHECK(!check(padded, size + 1, e, sig, size, 32, 32, hash));
    EVP_PKEY_free(key);
}

static void short_keys(void)
{
    /* Below 2048 bits, even when padded, and above 4096. */
    static const int sizes[] = {2040, 1024, 4104};
    for (unsigned i = 0; i < 3; ++i) {
        EVP_PKEY *key = rsa_key(sizes[i], 65537);
        uint8_t n[TLS_RSA_BYTES + 8], text[10] = {0}, hash[32], sig[TLS_RSA_BYTES + 8];
        size_t size = modulus(key, n);
        size_t sig_size = sign(key, EVP_sha256(), -1, text, sizeof text, sig);
        tls_hash(32, text, sizeof text, hash);
        CHECK(!check(n, size, 65537, sig, sig_size, -1, 32, hash));
        EVP_PKEY_free(key);
    }
}

static size_t part(EVP_PKEY *key, const char *name, uint8_t *out, size_t size)
{
    BIGNUM *v = NULL;
    REQUIRE(EVP_PKEY_get_bn_param(key, name, &v));
    REQUIRE(BN_bn2binpad(v, out, (int)size) == (int)size);
    BN_free(v);
    return size;
}

static void signing(int bits)
{
    EVP_PKEY *key = rsa_key(bits, 65537);
    static uint8_t n[TLS_RSA_BYTES], p[256], q[256], dp[256], dq[256], qinv[256];
    size_t size = modulus(key, n), half = size / 2;
    part(key, OSSL_PKEY_PARAM_RSA_FACTOR1, p, half);
    part(key, OSSL_PKEY_PARAM_RSA_FACTOR2, q, half);
    part(key, OSSL_PKEY_PARAM_RSA_EXPONENT1, dp, half);
    part(key, OSSL_PKEY_PARAM_RSA_EXPONENT2, dq, half);
    part(key, OSSL_PKEY_PARAM_RSA_COEFFICIENT1, qinv, half);
    tls_rsa_private_t priv = {n, p, q, dp, dq, qinv, (uint16_t)size, (uint16_t)half,
                                  (uint16_t)half, (uint16_t)half, (uint16_t)half, 65537};
    static const unsigned hashes[] = {32, 48, 64};
    for (unsigned h = 0; h < 3; ++h) {
        for (int pss = 0; pss < 2; ++pss) {
            uint8_t text[64], hash[64], salt[64], io[TLS_RSA_BYTES];
            unsigned hs = hashes[h];
            fresh(text, sizeof text);
            fresh(salt, sizeof salt);
            tls_hash(hs, text, sizeof text, hash);
            tls_rsa_encode(&priv, pss ? (int)hs : -1, salt, hs, hash, io);
            tls_rsa_sign_t job;
            tls_rsa_sign_start(&job);
            unsigned steps = 1;
            while (!tls_rsa_sign_step(&job, &priv, io, 40000))
                ++steps;
            CHECK(steps > 10);
            CHECK(check(n, size, 65537, io, size, pss ? (int)hs : -1, hs, hash));
            EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new(key, NULL);
            REQUIRE(ctx && EVP_PKEY_verify_init(ctx) == 1);
            REQUIRE(EVP_PKEY_CTX_set_signature_md(ctx, md_of(hs)) == 1);
            if (pss) {
                REQUIRE(EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_PSS_PADDING) == 1);
                REQUIRE(EVP_PKEY_CTX_set_rsa_pss_saltlen(ctx, (int)hs) == 1);
            }
            CHECK_EQ(EVP_PKEY_verify(ctx, io, size, hash, hs), 1);
            EVP_PKEY_CTX_free(ctx);
        }
    }
    EVP_PKEY_free(key);
}

int main(void)
{
    digests();
    static const char *const labels[] = {"key", "iv", "finished", "derived", "c hs traffic",
                                         "s hs traffic", "c ap traffic", "s ap traffic", "traffic upd"};
    for (unsigned i = 0; i < sizeof labels / sizeof *labels; ++i) {
        for (unsigned size = 32; size <= 48; size += 16) {
            label(size, labels[i], false, size);
            label(size, labels[i], true, size);
            label(size, labels[i], false, 12);
            label(size, labels[i], false, 16);
        }
    }
    label(32, "long output", true, 64);
    extract(32);
    extract(48);
    for (size_t out = 1; out <= 200; out += 13) {
        prf(32, out);
        prf(48, out);
    }
    for (int i = 0; i < 16; ++i)
        agreement();
    small_order();
    for (unsigned cipher = TLS_CHACHA; cipher <= TLS_AES256; ++cipher) {
        for (size_t i = 0; i < 70; ++i) {
            aead(cipher, i, 13);
            aead(cipher, 16384 - i, 5);
        }
        aead(cipher, 16384, 13);
    }
    verification(2048, 65537);
    verification(3072, 65537);
    verification(4096, 65537);
    verification(2048, 3);
    short_keys();
    signing(2048);
    signing(3072);
    signing(4096);
    if (!test_failures)
        puts("Native hashes, HKDF, PRF, X25519, AEADs and RSA match OpenSSL");
    TEST_END();
}
