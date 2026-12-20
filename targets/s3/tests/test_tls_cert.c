/* The restricted certificate profile, with a test CA and leaves made by
 * OpenSSL for this run only. */
#include "test.h"
#include "tls_chain.h"
#include "../tls/cert.h"
#include <openssl/core_names.h>
#include <time.h>

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

enum { DAY = 86400 };
static const char *const HOST = "tls.example.test";
static int64_t now;
static chain_cert_t ca, other_ca;
static EVP_PKEY *leaf_key;

static chain_spec_t authority(const char *name)
{
    return (chain_spec_t){
        .name = name, .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth,clientAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
}

static chain_spec_t server(const char *san)
{
    return (chain_spec_t){
        .name = "tls.example.test", .san = san, .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature,keyEncipherment", .purpose = "serverAuth",
        .from = now - DAY, .until = now + 90 * DAY, .key = leaf_key,
    };
}

static bool accepts(const chain_cert_t *leaf, const chain_cert_t *issuer, const char *host,
                    int64_t when, tls_rsa_t *key)
{
    uint8_t pin[2][32] = {{0}};
    tls_hash(ca.der, ca.size, pin[1]);
    tls_peer_t peer = {host, (const uint8_t (*)[32])pin, 2, when};
    tls_rsa_t unused;
    return tls_certificate(&peer, leaf->der, leaf->size, issuer->der, issuer->size, key ? key : &unused);
}

static bool make_leaf(chain_cert_t *leaf, chain_spec_t spec)
{
    bool ok = chain_make(leaf, &spec, &ca);
    REQUIRE(ok);
    bool result = accepts(leaf, &ca, HOST, now, NULL);
    chain_free(leaf);
    return result;
}

static void good_chain(void)
{
    chain_cert_t leaf;
    chain_spec_t spec = server("DNS:other.example.test,DNS:tls.example.test,DNS:*.wild.example.test");
    REQUIRE(chain_make(&leaf, &spec, &ca));
    tls_rsa_t key;
    CHECK(accepts(&leaf, &ca, HOST, now, &key));
    uint8_t expected[TLS_MODULUS];
    BIGNUM *n = NULL;
    REQUIRE(EVP_PKEY_get_bn_param(leaf_key, OSSL_PKEY_PARAM_RSA_N, &n));
    REQUIRE(BN_bn2binpad(n, expected, TLS_MODULUS) == TLS_MODULUS);
    BN_free(n);
    CHECK(!memcmp(key.n, expected, TLS_MODULUS));

    /* Names. */
    CHECK(accepts(&leaf, &ca, "other.example.test", now, NULL));
    CHECK(accepts(&leaf, &ca, "a.wild.example.test", now, NULL));
    CHECK(!accepts(&leaf, &ca, "wrong.example.test", now, NULL));
    CHECK(!accepts(&leaf, &ca, "example.test", now, NULL));
    CHECK(!accepts(&leaf, &ca, "tls.example.test.evil", now, NULL));
    CHECK(!accepts(&leaf, &ca, "tls.example.tes", now, NULL));
    CHECK(!accepts(&leaf, &ca, "wild.example.test", now, NULL));
    CHECK(!accepts(&leaf, &ca, "a.b.wild.example.test", now, NULL));
    CHECK(!accepts(&leaf, &ca, ".wild.example.test", now, NULL));

    /* Time: the leaf and the issuer must both be valid. */
    CHECK(accepts(&leaf, &ca, HOST, now - DAY, NULL));
    CHECK(!accepts(&leaf, &ca, HOST, now - DAY - 1, NULL));
    CHECK(accepts(&leaf, &ca, HOST, now + 90 * DAY, NULL));
    CHECK(!accepts(&leaf, &ca, HOST, now + 90 * DAY + 1, NULL));

    /* Trust: only the pinned issuer DER, sent as the issuer. */
    uint8_t pin[32];
    tls_hash(other_ca.der, other_ca.size, pin);
    tls_peer_t peer = {HOST, (const uint8_t (*)[32])pin, 1, now};
    CHECK(!tls_certificate(&peer, leaf.der, leaf.size, ca.der, ca.size, &key));
    CHECK(!accepts(&leaf, &other_ca, HOST, now, NULL));
    CHECK(!accepts(&ca, &leaf, HOST, now, NULL));
    CHECK(!accepts(&ca, &ca, HOST, now, NULL));

    /* Any changed bit in the leaf is refused. Truncations too. */
    for (size_t i = 0; i < leaf.size; ++i) {
        leaf.der[i] ^= 1u << (i % 8);
        CHECK(!accepts(&leaf, &ca, HOST, now, NULL));
        leaf.der[i] ^= 1u << (i % 8);
    }
    for (size_t size = 0; size < leaf.size; ++size) {
        chain_cert_t cut = leaf;
        cut.size = size;
        CHECK(!accepts(&cut, &ca, HOST, now, NULL));
    }
    CHECK(accepts(&leaf, &ca, HOST, now, NULL));
    chain_free(&leaf);
}

/* Changes to the issuer, pinned again each time so that its parser runs. */
static void issuer_changes(void)
{
    chain_cert_t leaf;
    chain_spec_t spec = server("DNS:tls.example.test");
    REQUIRE(chain_make(&leaf, &spec, &ca));
    static uint8_t copy[4096];
    REQUIRE(ca.size <= sizeof copy);
    uint8_t pin[32];
    tls_rsa_t key;
    for (size_t i = 0; i <= ca.size; ++i) {
        for (unsigned bit = 0; bit < 8; bit += 3) {
            memcpy(copy, ca.der, ca.size);
            size_t size = ca.size;
            if (i < ca.size)
                copy[i] ^= 1u << ((i + bit) % 8);
            else
                size = bit;
            tls_hash(copy, size, pin);
            tls_peer_t peer = {HOST, (const uint8_t (*)[32])pin, 1, now};
            (void)tls_certificate(&peer, leaf.der, leaf.size, copy, size, &key);
        }
    }
    for (size_t size = 0; size < ca.size; ++size) {
        tls_hash(ca.der, size, pin);
        tls_peer_t peer = {HOST, (const uint8_t (*)[32])pin, 1, now};
        CHECK(!tls_certificate(&peer, leaf.der, leaf.size, ca.der, size, &key));
    }
    chain_free(&leaf);
}

static void profile(void)
{
    chain_cert_t leaf;
    chain_spec_t spec;

    /* Wildcards cover one left-most label, and only as "*.". */
    spec = server("DNS:*.example.test");
    CHECK(make_leaf(&leaf, spec));
    spec = server("DNS:*.test");
    REQUIRE(chain_make(&leaf, &spec, &ca));
    CHECK(!accepts(&leaf, &ca, "example.test", now, NULL));
    chain_free(&leaf);
    spec = server("DNS:t*.example.test");
    CHECK(!make_leaf(&leaf, spec));
    spec = server("DNS:*ls.example.test");
    CHECK(!make_leaf(&leaf, spec));
    spec = server("DNS:*.*.test");
    CHECK(!make_leaf(&leaf, spec));
    spec = server("DNS:tls.*.test");
    CHECK(!make_leaf(&leaf, spec));
    spec = server("DNS:*");
    CHECK(!make_leaf(&leaf, spec));
    spec = server("DNS:TLS.Example.TEST");
    CHECK(make_leaf(&leaf, spec));

    /* The common name never identifies the host. */
    spec = server("DNS:other.example.test");
    CHECK(!make_leaf(&leaf, spec));
    spec = server(NULL);
    CHECK(!make_leaf(&leaf, spec));
    spec = server("IP:127.0.0.1,DNS:tls.example.test");
    CHECK(!make_leaf(&leaf, spec));

    /* Purpose, usage and constraints of the leaf. */
    spec = server("DNS:tls.example.test");
    spec.purpose = NULL;
    CHECK(!make_leaf(&leaf, spec));
    spec.purpose = "clientAuth";
    CHECK(!make_leaf(&leaf, spec));
    spec.purpose = "clientAuth,serverAuth";
    CHECK(make_leaf(&leaf, spec));
    spec.purpose = "serverAuth";
    spec.basic = "critical,CA:TRUE";
    CHECK(!make_leaf(&leaf, spec));
    spec.basic = NULL;
    CHECK(!make_leaf(&leaf, spec));
    spec.basic = "CA:FALSE";
    CHECK(make_leaf(&leaf, spec));
    spec.usage = "critical,keyEncipherment";
    CHECK(!make_leaf(&leaf, spec));
    spec.usage = "critical,digitalSignature,keyCertSign";
    CHECK(!make_leaf(&leaf, spec));
    spec.usage = NULL;
    CHECK(!make_leaf(&leaf, spec));
    spec.usage = "digitalSignature";
    CHECK(make_leaf(&leaf, spec));

    /* Validity periods. */
    spec = server("DNS:tls.example.test");
    spec.from = now - 10 * DAY;
    spec.until = now - DAY;
    CHECK(!make_leaf(&leaf, spec));
    spec.from = now + DAY;
    spec.until = now + 10 * DAY;
    CHECK(!make_leaf(&leaf, spec));
    /* GeneralizedTime, used from 2050 on, is outside the profile. */
    spec.from = now - DAY;
    spec.until = 2556144000; /* 2051-01-01 */
    CHECK(!make_leaf(&leaf, spec));

    /* Keys: RSA-2048 only. */
    spec = server("DNS:tls.example.test");
    spec.key = NULL;
    spec.bits = 3072;
    CHECK(!make_leaf(&leaf, spec));
    spec.bits = 1024;
    CHECK(!make_leaf(&leaf, spec));
    spec.bits = 0;
    CHECK(!make_leaf(&leaf, spec));
}

static void issuers(void)
{
    chain_cert_t leaf, impostor, weak;
    chain_spec_t spec = server("DNS:tls.example.test");
    /* Same issuer name, other key: the pin fails, and so does the signature. */
    chain_spec_t same = authority("SumiOS test CA");
    REQUIRE(chain_make(&impostor, &same, NULL));
    REQUIRE(chain_make(&leaf, &spec, &impostor));
    CHECK(!accepts(&leaf, &impostor, HOST, now, NULL));
    CHECK(!accepts(&leaf, &ca, HOST, now, NULL));
    chain_free(&leaf);
    chain_free(&impostor);

    /* A pinned issuer must itself be a valid CA in the profile. */
    chain_spec_t bad[] = {authority("SumiOS test CA"), authority("SumiOS test CA"),
                          authority("SumiOS test CA"), authority("SumiOS test CA"),
                          authority("SumiOS test CA")};
    bad[0].basic = "critical,CA:FALSE";
    bad[1].usage = "critical,digitalSignature";
    bad[2].purpose = "clientAuth";
    bad[3].until = now - 1;
    bad[4].bits = 3072;
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        REQUIRE(chain_make(&weak, &bad[i], NULL));
        REQUIRE(chain_make(&leaf, &spec, &weak));
        uint8_t pin[32];
        tls_rsa_t key;
        tls_hash(weak.der, weak.size, pin);
        tls_peer_t peer = {HOST, (const uint8_t (*)[32])pin, 1, now};
        CHECK(!tls_certificate(&peer, leaf.der, leaf.size, weak.der, weak.size, &key));
        chain_free(&leaf);
        chain_free(&weak);
    }

    /* A CA without a path length is fine. */
    chain_spec_t open = authority("SumiOS open CA");
    open.basic = "critical,CA:TRUE";
    REQUIRE(chain_make(&weak, &open, NULL));
    REQUIRE(chain_make(&leaf, &spec, &weak));
    uint8_t pin[32];
    tls_rsa_t key;
    tls_hash(weak.der, weak.size, pin);
    tls_peer_t peer = {HOST, (const uint8_t (*)[32])pin, 1, now};
    CHECK(tls_certificate(&peer, leaf.der, leaf.size, weak.der, weak.size, &key));
    chain_free(&leaf);
    chain_free(&weak);
}

int main(void)
{
    now = time(NULL);
    leaf_key = EVP_RSA_gen(2048);
    chain_spec_t spec = authority("SumiOS test CA");
    REQUIRE(leaf_key && chain_make(&ca, &spec, NULL));
    spec = authority("SumiOS other CA");
    REQUIRE(chain_make(&other_ca, &spec, NULL));
    good_chain();
    issuer_changes();
    profile();
    issuers();
    chain_free(&ca);
    chain_free(&other_ca);
    EVP_PKEY_free(leaf_key);
    if (!test_failures)
        puts("Certificate profile checks pass");
    TEST_END();
}
