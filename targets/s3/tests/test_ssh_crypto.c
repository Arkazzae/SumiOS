/* The primitives under the SSH client: Ed25519 against RFC 8032 and
 * OpenSSL, the raw ChaCha20 block and Poly1305 under OpenSSH's
 * chacha20-poly1305 against RFC 8439 and OpenSSL. */
#include "test.h"
#include "../ssh/ed25519.h"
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

static void hex(uint8_t *out, const char *s)
{
    for (size_t i = 0; s[2 * i]; ++i) {
        unsigned v;
        REQUIRE(sscanf(s + 2 * i, "%2x", &v) == 1);
        out[i] = (uint8_t)v;
    }
}

static bool verify(const uint8_t key[32], const uint8_t sig[64], const void *m, size_t n, unsigned budget)
{
    ed_verify_t v;
    if (!ed_verify_start(&v, key, sig, m, n))
        return false;
    unsigned calls = 1;
    while (!ed_verify_step(&v, budget))
        ++calls;
    REQUIRE(calls >= 253 / budget);
    return ed_verify_result(&v);
}

/* In steps of a budget, with the public key that came out. */
static void sign(const uint8_t seed[32], const void *m, size_t n, unsigned budget, uint8_t key[32], uint8_t sig[64])
{
    static const ed_sign_t zero;
    ed_sign_t j;
    unsigned calls = 1;
    ed_sign_start(&j, seed);
    while (!ed_sign_step(&j, m, n, budget))
        ++calls;
    REQUIRE(calls >= 512 / budget && calls <= 512 / budget + 3);
    CHECK(ed_sign_result(&j, m, n, key, sig));
    CHECK(!memcmp(&j, &zero, sizeof j));
    CHECK(!ed_sign_result(&j, m, n, key, sig));
}

/* RFC 8032 section 7.1, tests 1 to 3 and SHA(abc). */
static void rfc8032(void)
{
    static const struct {
        const char *seed, *key, *message, *signature;
    } t[] = {
        {"9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60",
         "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "",
         "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b"},
        {"4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb",
         "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", "72",
         "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00"},
        {"c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7",
         "fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", "af82",
         "6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"},
        {"833fe62409237b9d62ec77587520911e9a759cec1d19755b7da901b96dca3d42",
         "ec172b93ad5e563bf4932c70e1245034c35467ef2efd4d64ebf819683467e2bf",
         "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd"
         "454d4423643ce80e2a9ac94fa54ca49f",
         "dc2a4459e7369633a52b1bf277839a00201009a3efbf3ecb69bea2186c26b58909351fc9ac90b3ecfdfbc7c66431e0303dca179c138ac17ad9bef1177331a704"},
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; ++i) {
        uint8_t seed[32], key[32], m[65] = {0}, sig[64], mine[64], pub[32];
        size_t n = strlen(t[i].message) / 2;
        hex(seed, t[i].seed);
        hex(key, t[i].key);
        hex(m, t[i].message);
        hex(sig, t[i].signature);
        CHECK(verify(key, sig, m, n, 7));
        CHECK(verify(key, sig, m, n, 300));
        ed_public(seed, pub);
        CHECK(!memcmp(pub, key, 32));
        for (unsigned budget = 1; budget <= 1000; budget = budget * 3 + 7) {
            memset(pub, 0, 32);
            sign(seed, m, n, budget, pub, mine);
            CHECK(!memcmp(mine, sig, 64) && !memcmp(pub, key, 32));
        }
        /* One flipped bit anywhere in the signature, key or message. */
        for (unsigned bit = 0; bit < 512; bit += 37) {
            uint8_t bad[64];
            memcpy(bad, sig, 64);
            bad[bit / 8] ^= (uint8_t)(1u << (bit % 8));
            CHECK(!verify(key, bad, m, n, 64));
        }
        for (unsigned bit = 0; bit < 256; bit += 29) {
            uint8_t bad[32];
            memcpy(bad, key, 32);
            bad[bit / 8] ^= (uint8_t)(1u << (bit % 8));
            CHECK(!verify(bad, sig, m, n, 64));
        }
        if (n) {
            m[n - 1] ^= 1;
            CHECK(!verify(key, sig, m, n, 64));
        }
        CHECK(!verify(key, sig, m, n + 1, 64));
    }
}

/* S + L passes a check that skips the range test: it must be refused. */
static void malleable(void)
{
    static const uint8_t l[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7,
                                  0xa2, 0xde, 0xf9, 0xde, 0x14, [31] = 0x10};
    uint8_t seed[32], key[32], sig[64], m[5] = {104, 101, 108, 108, 111};
    RAND_bytes(seed, 32);
    ed_public(seed, key);
    sign(seed, m, sizeof m, 64, key, sig);
    CHECK(verify(key, sig, m, sizeof m, 64));
    unsigned carry = 0;
    for (unsigned i = 0; i < 32; ++i) {
        carry += sig[32 + i] + l[i];
        sig[32 + i] = (uint8_t)carry;
        carry >>= 8;
    }
    CHECK(!carry);
    CHECK(!verify(key, sig, m, sizeof m, 64));
    /* A key with y = p + 1, not canonical, and the encoding of x = -0. */
    uint8_t bad[32];
    memset(bad, 0xff, 32);
    bad[0] = 0xee;
    bad[31] = 0x7f;
    CHECK(!verify(bad, sig, m, sizeof m, 64));
    memset(bad, 0, 32);
    bad[0] = 1;
    bad[31] = 0x80;
    CHECK(!verify(bad, sig, m, sizeof m, 64));
}

/* Fresh keys and messages, both ways against OpenSSL. */
static void openssl(void)
{
    for (unsigned round = 0; round < 24; ++round) {
        uint8_t seed[32], key[32], mine[32], m[200], sig[64], ours[64];
        size_t n = round * 8, sig_size = 64, key_size = 32;
        REQUIRE(RAND_bytes(seed, 32) == 1 && RAND_bytes(m, sizeof m) == 1);
        EVP_PKEY *k = EVP_PKEY_new_raw_private_key(EVP_PKEY_ED25519, NULL, seed, 32);
        REQUIRE(k && EVP_PKEY_get_raw_public_key(k, key, &key_size) == 1);
        EVP_MD_CTX *c = EVP_MD_CTX_new();
        REQUIRE(EVP_DigestSignInit(c, NULL, NULL, NULL, k) == 1);
        REQUIRE(EVP_DigestSign(c, sig, &sig_size, m, n) == 1);
        ed_public(seed, mine);
        CHECK(!memcmp(mine, key, 32));
        CHECK(verify(key, sig, m, n, 16));
        sign(seed, m, n, 10, mine, ours);
        CHECK(!memcmp(ours, sig, 64));
        sig[round % 64] ^= 0x40;
        CHECK(!verify(key, sig, m, n, 16));
        EVP_MD_CTX_free(c);
        EVP_PKEY_free(k);
    }
}

static void poly(void)
{
    /* RFC 8439 section 2.5.2: 34 bytes, so the last block is partial. */
    uint8_t key[32], tag[16], want[16];
    hex(key, "85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b");
    hex(want, "a8061dc1305136c6c22b8baf0c0127a9");
    tls_poly1305(key, (const uint8_t *)"Cryptographic Forum Research Group", 34, tag);
    CHECK(!memcmp(tag, want, 16));
    for (size_t n = 0; n < 100; ++n) {
        uint8_t m[100], expected[16];
        size_t size = sizeof expected;
        REQUIRE(RAND_bytes(key, 32) == 1 && RAND_bytes(m, sizeof m) == 1);
        EVP_MAC *mac = EVP_MAC_fetch(NULL, "POLY1305", NULL);
        EVP_MAC_CTX *c = EVP_MAC_CTX_new(mac);
        REQUIRE(c && EVP_MAC_init(c, key, 32, NULL) == 1 && EVP_MAC_update(c, m, n) == 1 &&
                EVP_MAC_final(c, expected, &size, size) == 1);
        tls_poly1305(key, m, n, tag);
        CHECK(!memcmp(tag, expected, 16));
        EVP_MAC_CTX_free(c);
        EVP_MAC_free(mac);
    }
}

static void chacha(void)
{
    for (unsigned round = 0; round < 8; ++round) {
        uint8_t key[32], nonce[12], data[200], copy[200], first[64], iv[16] = {1};
        int got;
        REQUIRE(RAND_bytes(key, 32) == 1 && RAND_bytes(nonce, 12) == 1 && RAND_bytes(data, sizeof data) == 1);
        memcpy(iv + 4, nonce, 12);
        EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
        REQUIRE(EVP_EncryptInit_ex(c, EVP_chacha20(), NULL, key, iv) == 1);
        REQUIRE(EVP_EncryptUpdate(c, copy, &got, data, (int)sizeof data) == 1 && got == (int)sizeof data);
        tls_chacha_xor(key, nonce, data, sizeof data);
        CHECK(!memcmp(data, copy, sizeof data));
        /* Block 0 is the keystream before the stream starts. */
        iv[0] = 0;
        memset(copy, 0, 64);
        REQUIRE(EVP_EncryptInit_ex(c, EVP_chacha20(), NULL, key, iv) == 1);
        REQUIRE(EVP_EncryptUpdate(c, copy + 64, &got, copy, 64) == 1);
        tls_chacha_block(key, nonce, 0, first);
        CHECK(!memcmp(first, copy + 64, 64));
        EVP_CIPHER_CTX_free(c);
    }
}

int main(void)
{
    rfc8032();
    malleable();
    openssl();
    poly();
    chacha();
    TEST_END();
}
