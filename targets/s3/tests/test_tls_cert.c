/* Certificate path validation: hierarchies made by OpenSSL for this run,
 * then the chains real services sent, checked against the built-in roots
 * at the date they were saved. */
#include "../tls/cert.h"
/* The built-in roots, or a copy with one of the test's. */
static const tls_root_t *const real_roots = tls_roots, *root_table = tls_roots;
#define tls_roots root_table
#define EC_KEY cert_ec_key /* also a type of OpenSSL */
#include "../tls/cert.c"
#undef EC_KEY
#include "test.h"
#include "tls_chain.h"
#include <openssl/pem.h>
#include <string.h>
#include <time.h>

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

enum { DAY = 86400, BUDGET = 40000 };
static const char *const HOST = "tls.example.test";
static int64_t now;
static unsigned long steps, checks;

/* Runs the path search the way the client does, in budgeted steps. The
 * certificates are copied into one buffer, as they arrive in a record. */
static int walk(const tls_peer_t *peer, const uint8_t *const *der, const size_t *size, unsigned count,
                    tls_key_t *leaf)
{
    static uint8_t base[16384];
    tls_chain_t chain;
    tls_verify_t verify;
    memset(&chain, 0, sizeof chain);
    size_t at = 0;
    for (unsigned i = 0; i < count; ++i) {
        REQUIRE(at + size[i] <= sizeof base && i < TLS_CHAIN);
        memcpy(base + at, der[i], size[i]);
        chain.at[i] = (uint16_t)at;
        chain.size[i] = (uint16_t)size[i];
        at += size[i];
    }
    chain.count = (uint8_t)count;
    int state = tls_chain_begin(&chain, peer, base, &verify);
    while (state == TLS_CHAIN_CHECK) {
        tls_public_t key;
        tls_chain_key(&chain, peer, base, &key);
        ++checks;
        while (!tls_verify_step(&verify, &key, BUDGET))
            ++steps;
        state = tls_chain_next(&chain, peer, base, &verify, tls_verify_result(&verify, &key));
    }
    if (state == TLS_CHAIN_DONE && leaf)
        CHECK(tls_chain_leaf(&chain, base, leaf));
    return state;
}

/* The same answer with the signatures that verified before and with none. */
static int validate(const tls_peer_t *peer, const uint8_t *const *der, const size_t *size, unsigned count,
                    tls_key_t *leaf)
{
    int warm = walk(peer, der, size, count, leaf);
    unsigned long before = checks;
    CHECK_EQ(walk(peer, der, size, count, NULL), warm);
    if (warm == TLS_CHAIN_DONE)
        CHECK_EQ(checks, before);
    __typeof__(verified) kept = verified;
    memset(&verified, 0, sizeof verified);
    CHECK_EQ(walk(peer, der, size, count, NULL), warm);
    verified = kept;
    return warm;
}

static bool accepts(const tls_peer_t *peer, const chain_cert_t *const *certs, unsigned count)
{
    const uint8_t *der[TLS_CHAIN];
    size_t size[TLS_CHAIN];
    for (unsigned i = 0; i < count; ++i) {
        der[i] = certs[i]->der;
        size[i] = certs[i]->size;
    }
    return validate(peer, der, size, count, NULL) == TLS_CHAIN_DONE;
}

static tls_peer_t trusting(const chain_cert_t *ca, const char *name, int64_t when)
{
    return (tls_peer_t){.name = name, .now = when, .ca = ca->der, .ca_size = ca->size};
}

static chain_spec_t authority(const char *name)
{
    return (chain_spec_t){
        .name = name, .basic = "critical,CA:TRUE",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
}

static chain_spec_t server(const char *san)
{
    return (chain_spec_t){
        .name = "tls.example.test", .san = san, .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature", .purpose = "serverAuth",
        .from = now - DAY, .until = now + 90 * DAY,
    };
}

static chain_cert_t root, ca;

/* One leaf below the P-256 test CA, trusted through it. */
static bool leaf_ok(chain_spec_t spec, const char *host)
{
    chain_cert_t leaf;
    REQUIRE(chain_make(&leaf, &spec, &ca));
    tls_peer_t peer = trusting(&ca, host, now);
    const chain_cert_t *list[] = {&leaf};
    bool ok = accepts(&peer, list, 1);
    chain_free(&leaf);
    return ok;
}

/* Three intermediates below a root, with every key type and most
 * signature kinds on the way. */
static void hierarchy(void)
{
    chain_spec_t spec = authority("Mid 1, P-384");
    spec.bits = 0;
    spec.curve = 384;
    spec.digest = 384; /* sha384WithRSAEncryption by the root */
    spec.basic = "critical,CA:TRUE,pathlen:2";
    chain_cert_t mid1, mid2, mid3, leaf;
    REQUIRE(chain_make(&mid1, &spec, &root));
    spec = authority("Mid 2, RSA-3072");
    spec.bits = 3072;
    spec.digest = 512; /* ecdsa-with-SHA512 on P-384 */
    spec.purpose = "serverAuth,clientAuth";
    REQUIRE(chain_make(&mid2, &spec, &mid1));
    spec = authority("Mid 3, RSA-4096");
    spec.bits = 4096;
    spec.pss = true;
    spec.digest = 384;
    spec.basic = "critical,CA:TRUE,pathlen:0";
    REQUIRE(chain_make(&mid3, &spec, &mid2));
    spec = server("DNS:tls.example.test");
    spec.pss = true;
    REQUIRE(chain_make(&leaf, &spec, &mid3));

    tls_peer_t peer = trusting(&root, HOST, now);
    const chain_cert_t *in_order[] = {&leaf, &mid3, &mid2, &mid1};
    const chain_cert_t *shuffled[] = {&leaf, &mid1, &mid3, &mid2};
    const chain_cert_t *with_root[] = {&leaf, &mid3, &mid2, &mid1, &root};
    CHECK(accepts(&peer, in_order, 4));
    CHECK(accepts(&peer, shuffled, 4));
    CHECK(accepts(&peer, with_root, 5));
    const chain_cert_t *gap[] = {&leaf, &mid3, &mid1};
    CHECK(!accepts(&peer, gap, 3));
    const chain_cert_t *leaf_last[] = {&mid3, &leaf, &mid2, &mid1};
    CHECK(!accepts(&peer, leaf_last, 4));

    /* The leaf key comes back for the handshake signature. */
    const uint8_t *der[] = {leaf.der, mid3.der, mid2.der, mid1.der};
    size_t size[] = {leaf.size, mid3.size, mid2.size, mid1.size};
    tls_key_t key;
    CHECK_EQ(validate(&peer, der, size, 4, &key), TLS_CHAIN_DONE);
    CHECK_EQ(key.type, TLS_KEY_P256);
    CHECK_EQ(key.size, 65);

    /* Trust through a pin of a certificate the server sends. */
    uint8_t pins[2][32] = {{0}};
    tls_peer_t pinned = {.name = HOST, .now = now, .pins = (const uint8_t (*)[32])pins, .pin_count = 2};
    tls_hash(32, mid2.der, mid2.size, pins[1]);
    CHECK(accepts(&pinned, in_order, 4));
    const chain_cert_t *short_path[] = {&leaf, &mid3, &mid2};
    CHECK(accepts(&pinned, short_path, 3));
    const chain_cert_t *below[] = {&leaf, &mid3};
    CHECK(!accepts(&pinned, below, 2));
    tls_hash(32, leaf.der, leaf.size, pins[0]);
    CHECK(accepts(&pinned, below, 2));
    memset(pins, 0, sizeof pins);
    tls_hash(32, root.der, root.size, pins[0]);
    CHECK(!accepts(&pinned, in_order, 4)); /* a pin only matches what was sent */
    CHECK(accepts(&pinned, with_root, 5));

    /* The built-in roots do not know the test root, sent or not. */
    tls_peer_t nothing = {.name = HOST, .now = now, .roots = true};
    CHECK(!accepts(&nothing, with_root, 5));

    /* Time: each certificate below the anchor must be valid. */
    peer.now = now - DAY - 1;
    CHECK(!accepts(&peer, in_order, 4));
    peer.now = now + 90 * DAY + 1;
    CHECK(!accepts(&peer, in_order, 4));
    peer.now = now + 90 * DAY;
    CHECK(accepts(&peer, in_order, 4));

    /* Changed bits in the leaf or the top intermediate, cut certificates. */
    peer.now = now;
    for (size_t i = 0; i < leaf.size; i += 3) {
        leaf.der[i] ^= (uint8_t)(1u << (i % 8));
        CHECK(!accepts(&peer, in_order, 4));
        leaf.der[i] ^= (uint8_t)(1u << (i % 8));
    }
    for (size_t i = 0; i < mid1.size; i += 7) {
        mid1.der[i] ^= (uint8_t)(0x80u >> (i % 8));
        CHECK(!accepts(&peer, in_order, 4));
        mid1.der[i] ^= (uint8_t)(0x80u >> (i % 8));
    }
    for (size_t cut = 0; cut < mid3.size; cut += 5) {
        chain_cert_t copy = mid3;
        copy.size = cut;
        const chain_cert_t *list[] = {&leaf, &copy, &mid2, &mid1};
        CHECK(!accepts(&peer, list, 4));
    }
    CHECK(accepts(&peer, in_order, 4));
    chain_free(&leaf);
    chain_free(&mid3);
    chain_free(&mid2);
    chain_free(&mid1);
}

/* pathLenConstraint counts the intermediates below a CA. */
static void path_lengths(void)
{
    chain_spec_t spec = authority("Limited root");
    spec.basic = "critical,CA:TRUE,pathlen:0";
    chain_cert_t limited, mid, leaf;
    REQUIRE(chain_make(&limited, &spec, NULL));
    spec = authority("Mid");
    REQUIRE(chain_make(&mid, &spec, &limited));
    chain_spec_t leaf_spec = server("DNS:tls.example.test");
    REQUIRE(chain_make(&leaf, &leaf_spec, &mid));
    tls_peer_t peer = trusting(&limited, HOST, now);
    const chain_cert_t *list[] = {&leaf, &mid};
    CHECK(!accepts(&peer, list, 2));
    chain_free(&leaf);
    REQUIRE(chain_make(&leaf, &leaf_spec, &limited));
    const chain_cert_t *direct[] = {&leaf};
    CHECK(accepts(&peer, direct, 1));
    chain_free(&leaf);
    chain_free(&mid);

    /* An intermediate with pathlen:0 and another one below it. */
    spec = authority("Mid 0");
    spec.basic = "critical,CA:TRUE,pathlen:0";
    chain_cert_t mid0, mid1;
    REQUIRE(chain_make(&mid0, &spec, &root));
    spec = authority("Mid 1");
    REQUIRE(chain_make(&mid1, &spec, &mid0));
    REQUIRE(chain_make(&leaf, &leaf_spec, &mid1));
    peer = trusting(&root, HOST, now);
    const chain_cert_t *deep[] = {&leaf, &mid1, &mid0};
    CHECK(!accepts(&peer, deep, 3));
    chain_free(&leaf);
    REQUIRE(chain_make(&leaf, &leaf_spec, &mid0));
    const chain_cert_t *shallow[] = {&leaf, &mid0};
    CHECK(accepts(&peer, shallow, 2));
    chain_free(&leaf);
    chain_free(&mid1);
    chain_free(&mid0);
    chain_free(&limited);

    /* Up to TLS_DEPTH - 1 intermediates. */
    chain_cert_t level[TLS_DEPTH];
    const chain_cert_t *path[TLS_CHAIN];
    spec = authority("Level");
    REQUIRE(chain_make(&level[0], &spec, &root));
    for (unsigned i = 1; i < TLS_DEPTH; ++i)
        REQUIRE(chain_make(&level[i], &spec, &level[i - 1]));
    peer = trusting(&root, HOST, now);
    for (unsigned depth = 1; depth <= TLS_DEPTH; ++depth) {
        REQUIRE(chain_make(&leaf, &leaf_spec, &level[depth - 1]));
        path[0] = &leaf;
        for (unsigned i = 0; i < depth; ++i)
            path[1 + i] = &level[depth - 1 - i];
        CHECK_EQ(accepts(&peer, path, 1 + depth), depth < TLS_DEPTH);
        chain_free(&leaf);
    }
    for (unsigned i = 0; i < TLS_DEPTH; ++i)
        chain_free(&level[i]);
}

static void leaves(void)
{
    chain_spec_t spec = server("DNS:other.example.test,DNS:tls.example.test,DNS:*.wild.example.test");
    CHECK(leaf_ok(spec, HOST));
    CHECK(leaf_ok(spec, "other.example.test"));
    CHECK(leaf_ok(spec, "a.wild.example.test"));
    CHECK(!leaf_ok(spec, "wrong.example.test"));
    CHECK(!leaf_ok(spec, "example.test"));
    CHECK(!leaf_ok(spec, "tls.example.test.evil"));
    CHECK(!leaf_ok(spec, "wild.example.test"));
    CHECK(!leaf_ok(spec, "a.b.wild.example.test"));
    CHECK(!leaf_ok(spec, "TLS.example.test"));
    CHECK(!leaf_ok(spec, ""));

    /* Wildcards cover one whole left-most label. */
    CHECK(!leaf_ok(server("DNS:*.test"), "example.test"));
    CHECK(!leaf_ok(server("DNS:t*.example.test"), HOST));
    CHECK(!leaf_ok(server("DNS:*.*.test"), HOST));
    CHECK(!leaf_ok(server("DNS:tls.*.test"), HOST));
    CHECK(leaf_ok(server("DNS:TLS.Example.TEST"), HOST));

    /* The common name never names the host. IP literals match iPAddress only. */
    CHECK(!leaf_ok(server(NULL), HOST));
    CHECK(!leaf_ok(server("DNS:other.example.test"), HOST));
    spec = server("IP:192.0.2.7,IP:2001:db8::1,DNS:192.0.2.8");
    CHECK(leaf_ok(spec, "192.0.2.7"));
    CHECK(leaf_ok(spec, "2001:db8::1"));
    CHECK(leaf_ok(spec, "2001:db8:0:0:0:0:0:1"));
    CHECK(leaf_ok(spec, "2001:0db8::0001"));
    CHECK(!leaf_ok(spec, "192.0.2.8"));
    CHECK(!leaf_ok(spec, "192.0.2.70"));
    CHECK(!leaf_ok(spec, "2001:db8::2"));
    CHECK(!leaf_ok(spec, "::ffff:192.0.2.7"));

    /* Purposes, usages and constraints: absent means unrestricted. */
    spec = server("DNS:tls.example.test");
    spec.purpose = NULL;
    CHECK(leaf_ok(spec, HOST));
    spec.purpose = "clientAuth";
    CHECK(!leaf_ok(spec, HOST));
    spec.purpose = "clientAuth,serverAuth";
    CHECK(leaf_ok(spec, HOST));
    spec.purpose = "anyExtendedKeyUsage";
    CHECK(leaf_ok(spec, HOST));
    spec.purpose = "serverAuth";
    spec.usage = NULL;
    CHECK(leaf_ok(spec, HOST));
    spec.usage = "critical,keyEncipherment";
    CHECK(!leaf_ok(spec, HOST));
    spec.usage = "digitalSignature,keyEncipherment";
    CHECK(leaf_ok(spec, HOST));
    spec.basic = NULL;
    CHECK(leaf_ok(spec, HOST));
    spec.basic = "critical,CA:TRUE";
    CHECK(!leaf_ok(spec, HOST));

    /* Validity, in both date forms. */
    spec = server("DNS:tls.example.test");
    spec.from = now - 10 * DAY;
    spec.until = now - 1;
    CHECK(!leaf_ok(spec, HOST));
    spec.from = now + 1;
    spec.until = now + 10 * DAY;
    CHECK(!leaf_ok(spec, HOST));
    spec.from = now;
    spec.until = 2556144000; /* 2051-01-01, GeneralizedTime */
    CHECK(leaf_ok(spec, HOST));
    spec.from = 2524608000; /* 2050-01-01 */
    CHECK(!leaf_ok(spec, HOST));

    spec = server("DNS:tls.example.test");
    spec.unknown = true;
    CHECK(!leaf_ok(spec, HOST));

    /* Keys: RSA 2048 to 4096 bits, P-256 and P-384; the issuer hashes with SHA-512. */
    spec = server("DNS:tls.example.test");
    spec.curve = 384;
    spec.digest = 512;
    CHECK(leaf_ok(spec, HOST));
    spec.curve = 0;
    spec.bits = 2048;
    CHECK(leaf_ok(spec, HOST));
    spec.bits = 4096;
    CHECK(leaf_ok(spec, HOST));
    spec.bits = 1024;
    CHECK(!leaf_ok(spec, HOST));
    spec.bits = 2040;
    CHECK(!leaf_ok(spec, HOST));
}

/* What an issuing CA needs. */
static void issuers(void)
{
    chain_spec_t leaf_spec = server("DNS:tls.example.test");
    chain_spec_t mids[] = {authority("Mid"), authority("Mid"), authority("Mid"), authority("Mid"),
                           authority("Mid"), authority("Mid"), authority("Mid"), authority("Mid"),
                           authority("Mid")};
    static const bool good[] = {false, false, false, false, false, false, false, true, true};
    mids[0].basic = "critical,CA:FALSE";
    mids[1].basic = NULL;
    mids[2].usage = "critical,digitalSignature";
    mids[3].purpose = "clientAuth";
    mids[4].until = now - 1;
    mids[5].names = "critical,permitted;DNS:.example.test";
    mids[6].unknown = true;
    mids[7].purpose = "serverAuth";
    mids[7].digest = 512; /* sha512WithRSAEncryption by the root */
    mids[8].usage = NULL;
    for (unsigned i = 0; i < sizeof mids / sizeof *mids; ++i) {
        chain_cert_t mid, leaf;
        REQUIRE(chain_make(&mid, &mids[i], &root));
        REQUIRE(chain_make(&leaf, &leaf_spec, &mid));
        tls_peer_t peer = trusting(&root, HOST, now);
        const chain_cert_t *list[] = {&leaf, &mid};
        CHECK_EQ(accepts(&peer, list, 2), good[i]);
        chain_free(&leaf);
        chain_free(&mid);
    }

    /* Same issuer name, other key. */
    chain_spec_t spec = authority("SumiOS test CA");
    chain_cert_t impostor, leaf;
    REQUIRE(chain_make(&impostor, &spec, NULL));
    REQUIRE(chain_make(&leaf, &leaf_spec, &impostor));
    tls_peer_t peer = trusting(&ca, HOST, now);
    const chain_cert_t *fake[] = {&leaf, &impostor};
    CHECK(!accepts(&peer, fake, 2));
    chain_free(&leaf);
    chain_free(&impostor);

    /* The extra CA given by the user is checked too. */
    spec = authority("Expired CA");
    spec.until = now - 1;
    chain_cert_t old;
    REQUIRE(chain_make(&old, &spec, NULL));
    REQUIRE(chain_make(&leaf, &leaf_spec, &old));
    peer = trusting(&old, HOST, now);
    const chain_cert_t *only[] = {&leaf};
    CHECK(!accepts(&peer, only, 1));
    chain_free(&leaf);
    chain_free(&old);

    /* A self-signed server certificate given as the extra CA. */
    chain_spec_t self = server("DNS:tls.example.test,IP:192.168.1.10");
    chain_cert_t own;
    REQUIRE(chain_make(&own, &self, NULL));
    peer = trusting(&own, "192.168.1.10", now);
    const chain_cert_t *mine[] = {&own};
    CHECK(accepts(&peer, mine, 1));
    peer.name = "192.168.1.11";
    CHECK(!accepts(&peer, mine, 1));
    peer = trusting(&ca, HOST, now);
    CHECK(!accepts(&peer, mine, 1));
    chain_free(&own);
}

/* Chains real services sent, against the built-in roots. */
static void services(void)
{
    static const char *const hosts[] = {
        "api.github.com", "raw.githubusercontent.com", "api.open-meteo.com", "imap.gmail.com",
        "open-meteo.com", "coverartarchive.org",
        "archive.org", "musicbrainz.org",
    };
    const int64_t saved = 1797854400; /* 2026-12-21 12:00 UTC */
    for (unsigned h = 0; h < sizeof hosts / sizeof *hosts; ++h) {
        char path[256];
        snprintf(path, sizeof path, "targets/s3/tests/chains/%s.crt", hosts[h]);
        FILE *f = fopen(path, "r");
        REQUIRE(f);
        uint8_t *der[TLS_CHAIN] = {0};
        size_t size[TLS_CHAIN];
        unsigned count = 0;
        X509 *x;
        while (count < TLS_CHAIN && (x = PEM_read_X509(f, NULL, NULL, NULL))) {
            int n = i2d_X509(x, &der[count]);
            REQUIRE(n > 0);
            size[count++] = (size_t)n;
            X509_free(x);
        }
        fclose(f);
        REQUIRE(count >= 2);
        const uint8_t *const *list = (const uint8_t *const *)der;
        tls_peer_t peer = {.name = hosts[h], .now = saved, .roots = true};
        tls_key_t key;
        if (validate(&peer, list, size, count, &key) != TLS_CHAIN_DONE) {
            printf("%s: refused\n", hosts[h]);
            ++test_failures;
        }
        peer.name = "example.com";
        CHECK_EQ(validate(&peer, list, size, count, NULL), TLS_CHAIN_FAIL);
        peer.name = hosts[h];
        peer.now = saved + 400 * DAY;
        CHECK_EQ(validate(&peer, list, size, count, NULL), TLS_CHAIN_FAIL);
        peer.now = saved;
        peer.roots = false;
        CHECK_EQ(validate(&peer, list, size, count, NULL), TLS_CHAIN_FAIL);
        peer.roots = true;
        CHECK_EQ(validate(&peer, list, size, 1, NULL), TLS_CHAIN_FAIL);
        for (unsigned i = 0; i < count; ++i)
            OPENSSL_free(der[i]);
    }
}

/* One walk with the table as it is. The number of computed checks. */
static unsigned computed(const tls_peer_t *peer, const chain_cert_t *const *certs, unsigned count, int expect)
{
    const uint8_t *der[TLS_CHAIN];
    size_t size[TLS_CHAIN];
    for (unsigned i = 0; i < count; ++i) {
        der[i] = certs[i]->der;
        size[i] = certs[i]->size;
    }
    unsigned long before = checks;
    CHECK_EQ(walk(peer, der, size, count, NULL), expect);
    return (unsigned)(checks - before);
}

/* A chain like Wikipedia's, three P-384 signatures, whose signatures are all
 * remembered. What only the path decides must still refuse it. */
static void remembering(void)
{
    chain_spec_t spec = authority("Far root");
    spec.bits = 0;
    spec.curve = 384;
    spec.digest = 384;
    chain_cert_t far, top, mid, leaf, other;
    REQUIRE(chain_make(&far, &spec, NULL));
    spec.name = "Top";
    REQUIRE(chain_make(&top, &spec, &far));
    spec.name = "Mid";
    spec.until = now + 10 * DAY;
    REQUIRE(chain_make(&mid, &spec, &top));
    chain_spec_t leaf_spec = server("DNS:tls.example.test");
    leaf_spec.digest = 384;
    leaf_spec.until = now + 5 * DAY;
    REQUIRE(chain_make(&leaf, &leaf_spec, &mid));
    tls_peer_t peer = trusting(&far, HOST, now);
    const chain_cert_t *list[] = {&leaf, &mid, &top};
    enum { DONE = TLS_CHAIN_DONE, FAIL = TLS_CHAIN_FAIL };

    memset(&verified, 0, sizeof verified);
    CHECK_EQ(computed(&peer, list, 3, DONE), 3);
    CHECK_EQ(verified.count, 3);
    CHECK_EQ(computed(&peer, list, 3, DONE), 0);
    CHECK_EQ(computed(&peer, list, 3, DONE), 0);

    /* A changed signature, and a changed body under the old one. Neither
     * is remembered: the second try computes again. */
    leaf.der[leaf.size - 1] ^= 1;
    CHECK_EQ(computed(&peer, list, 3, FAIL), 1);
    CHECK_EQ(computed(&peer, list, 3, FAIL), 1);
    leaf.der[leaf.size - 1] ^= 1;
    size_t at = 0;
    while (at + 16 < leaf.size && memcmp(leaf.der + at, HOST, 16))
        ++at;
    REQUIRE(at + 16 < leaf.size); /* the common name, which no check reads */
    leaf.der[at] ^= 1;
    CHECK_EQ(computed(&peer, list, 3, FAIL), 1);
    CHECK_EQ(computed(&peer, list, 3, FAIL), 1);
    leaf.der[at] ^= 1;
    top.der[top.size - 1] ^= 1;
    CHECK_EQ(computed(&peer, list, 3, FAIL), 1);
    top.der[top.size - 1] ^= 1;
    CHECK_EQ(verified.count, 3);

    /* Dates, of the leaf and of an intermediate below a leaf that lasts longer. */
    peer.now = now + 6 * DAY;
    CHECK_EQ(computed(&peer, list, 3, FAIL), 0);
    peer.now = now;
    leaf_spec.until = now + 90 * DAY;
    REQUIRE(chain_make(&other, &leaf_spec, &mid));
    const chain_cert_t *longer[] = {&other, &mid, &top};
    CHECK_EQ(computed(&peer, longer, 3, DONE), 1);
    peer.now = now + 11 * DAY;
    CHECK_EQ(computed(&peer, longer, 3, FAIL), 0);
    peer.now = now;
    CHECK_EQ(computed(&peer, longer, 3, DONE), 0);
    chain_free(&other);

    peer.name = "wrong.example.test";
    CHECK_EQ(computed(&peer, list, 3, FAIL), 0);
    peer.name = HOST;

    /* An issuer of the same name, properly signed, with another key. */
    spec.name = "Mid";
    REQUIRE(chain_make(&other, &spec, &top));
    const chain_cert_t *wrong_key[] = {&leaf, &other, &top};
    CHECK_EQ(computed(&peer, wrong_key, 3, FAIL), 1);
    CHECK_EQ(computed(&peer, wrong_key, 3, FAIL), 1);
    chain_free(&other);

    /* The same name and key, so the leaf's signature is remembered, but no CA
     * or no right to sign. */
    spec.key = mid.key;
    spec.basic = "critical,CA:FALSE";
    REQUIRE(chain_make(&other, &spec, &top));
    const chain_cert_t *no_ca[] = {&leaf, &other, &top};
    CHECK_EQ(computed(&peer, no_ca, 3, FAIL), 0);
    chain_free(&other);
    spec.basic = "critical,CA:TRUE";
    spec.usage = "critical,digitalSignature";
    REQUIRE(chain_make(&other, &spec, &top));
    CHECK_EQ(computed(&peer, no_ca, 3, FAIL), 0);
    chain_free(&other);

    /* A top that allows no intermediate below it. */
    spec = authority("Top");
    spec.key = top.key;
    spec.basic = "critical,CA:TRUE,pathlen:0";
    REQUIRE(chain_make(&other, &spec, &far));
    const chain_cert_t *tight[] = {&leaf, &mid, &other};
    CHECK_EQ(computed(&peer, tight, 3, FAIL), 0);
    chain_free(&other);

    /* Trust: another CA, only the built-in roots, a CA of the same name, a pin. */
    peer = trusting(&ca, HOST, now);
    CHECK_EQ(computed(&peer, list, 3, FAIL), 0);
    peer = (tls_peer_t){.name = HOST, .now = now, .roots = true};
    CHECK_EQ(computed(&peer, list, 3, FAIL), 0);
    spec = authority("Far root");
    REQUIRE(chain_make(&other, &spec, NULL));
    peer = trusting(&other, HOST, now);
    CHECK_EQ(computed(&peer, list, 3, FAIL), 0);
    chain_free(&other);
    uint8_t pin[1][32];
    peer = (tls_peer_t){.name = HOST, .now = now, .pins = (const uint8_t (*)[32])pin, .pin_count = 1};
    tls_hash(32, far.der, far.size, pin[0]);
    CHECK_EQ(computed(&peer, list, 3, FAIL), 0);
    tls_hash(32, top.der, top.size, pin[0]);
    CHECK_EQ(computed(&peer, list, 3, DONE), 0);

    /* The extra CA itself, with the name and the key that verified: one with
     * an unknown critical extension, one that is no CA. Also without marks,
     * where the two signatures below it are computed first. */
    for (unsigned i = 0; i < 2; ++i) {
        spec = authority("Far root");
        spec.key = far.key;
        spec.unknown = i == 0;
        if (i)
            spec.basic = "critical,CA:FALSE";
        REQUIRE(chain_make(&other, &spec, NULL));
        peer = trusting(&far, HOST, now);
        CHECK_EQ(computed(&peer, list, 3, DONE), 0);
        peer = trusting(&other, HOST, now);
        CHECK_EQ(computed(&peer, list, 3, FAIL), 0);
        memset(&verified, 0, sizeof verified);
        CHECK_EQ(computed(&peer, list, 3, FAIL), 2);
        peer = trusting(&far, HOST, now);
        CHECK_EQ(computed(&peer, list, 3, DONE), 1);
        chain_free(&other);
    }

    /* A built-in root that allows two intermediates, then only one. None of
     * the real ones has a limit, so the test's root takes a place. */
    static tls_root_t table[64];
    cert_t parsed;
    tls_public_t key;
    REQUIRE(tls_root_count <= sizeof table / sizeof *table);
    memcpy(table, tls_roots, tls_root_count * sizeof *table);
    REQUIRE(parse(far.der, far.size, &parsed) && tls_cert_key(far.der, far.size, &key));
    table[1] = (tls_root_t){.subject = parsed.subject.p, .key = key.data, .subject_size = (uint16_t)parsed.subject.n,
                            .key_size = key.size, .type = key.type, .path = 2};
    root_table = table;
    peer = (tls_peer_t){.name = HOST, .now = now, .roots = true};
    CHECK_EQ(computed(&peer, list, 3, DONE), 1);
    CHECK_EQ(computed(&peer, list, 3, DONE), 0);
    table[1].path = 1;
    CHECK_EQ(computed(&peer, list, 3, FAIL), 0);
    memset(&verified, 0, sizeof verified);
    CHECK_EQ(computed(&peer, list, 3, FAIL), 2);
    root_table = real_roots;

    /* A path of remembered signatures ends at TLS_DEPTH too. The same links
     * fill the table through shorter paths first. */
    chain_cert_t level[TLS_DEPTH], end[TLS_DEPTH];
    spec = authority("Level");
    spec.bits = 0;
    leaf_spec = server("DNS:tls.example.test");
    peer = trusting(&ca, HOST, now);
    memset(&verified, 0, sizeof verified);
    for (unsigned i = 0; i < TLS_DEPTH; ++i) {
        const chain_cert_t *path[TLS_CHAIN];
        REQUIRE(chain_make(&level[i], &spec, i ? &level[i - 1] : &ca));
        REQUIRE(chain_make(&end[i], &leaf_spec, &level[i]));
        path[0] = &end[i];
        for (unsigned k = 0; k <= i; ++k)
            path[1 + k] = &level[i - k];
        memset(&verified, 0, sizeof verified);
        bool fits = i + 1 < TLS_DEPTH;
        computed(&peer, path, i + 2, fits ? DONE : FAIL);
        CHECK_EQ(computed(&peer, path, i + 2, fits ? DONE : FAIL), 0);
    }
    for (unsigned i = 0; i < TLS_DEPTH; ++i) {
        chain_free(&level[i]);
        chain_free(&end[i]);
    }

    /* One more than fits: the oldest goes, and comes back in place of the next. */
    chain_cert_t many[MARKS + 1];
    memset(&verified, 0, sizeof verified);
    for (unsigned i = 0; i <= MARKS; ++i) {
        const chain_cert_t *one[] = {&many[i]};
        REQUIRE(chain_make(&many[i], &leaf_spec, &ca));
        CHECK_EQ(computed(&peer, one, 1, DONE), 1);
        CHECK_EQ(verified.count, i < MARKS ? i + 1 : MARKS);
    }
    for (unsigned i = MARKS; i; --i) {
        const chain_cert_t *one[] = {&many[i]};
        CHECK_EQ(computed(&peer, one, 1, DONE), 0);
    }
    /* Every byte of a mark counts: with any one changed, it is another's. */
    const __typeof__(verified) full = verified;
    for (unsigned i = 0; i < MARK; ++i) {
        const chain_cert_t *last[] = {&many[MARKS]};
        verified.mark[0][i] ^= (uint8_t)(1u << (i % 8)); /* the ninth took the first place */
        CHECK_EQ(computed(&peer, last, 1, DONE), 1);
        verified = full;
        CHECK_EQ(computed(&peer, last, 1, DONE), 0);
    }
    const chain_cert_t *first[] = {&many[0]}, *second[] = {&many[1]}, *third[] = {&many[2]};
    CHECK_EQ(computed(&peer, first, 1, DONE), 1);
    CHECK_EQ(computed(&peer, third, 1, DONE), 0);
    CHECK_EQ(computed(&peer, second, 1, DONE), 1);
    for (unsigned i = 0; i <= MARKS; ++i)
        chain_free(&many[i]);
    chain_free(&leaf);
    chain_free(&mid);
    chain_free(&top);
    chain_free(&far);
}

/* Every input of a check changes the mark, and none can pass for its neighbour. */
static void marks(void)
{
    uint8_t text[200], hash[2][TLS_HASH_MAX], seen[16][MARK];
    for (unsigned i = 0; i < sizeof text; ++i)
        text[i] = (uint8_t)(i * 7);
    memcpy(hash[0], text + 97, TLS_HASH_MAX);
    memcpy(hash[1], text + 96, TLS_HASH_MAX);
    const tls_public_t key = {text, 97, TLS_KEY_P384, 0};
    const cert_t cert = {.signature = {text + 97 + 32, 70}, .scheme = {.kind = TLS_ECDSA, .hash = 32}};
    unsigned n = 0;
    mark_of(&cert, &key, hash[0], seen[n++]);
#define OTHER(change)                             \
    do {                                          \
        cert_t c = cert;                          \
        tls_public_t k = key;                     \
        const uint8_t *h = hash[0];               \
        change;                                   \
        mark_of(&c, &k, h, seen[n++]);            \
    } while (0)
    OTHER(k.type = TLS_KEY_P256);
    OTHER(k.e = 65537);
    OTHER(k.data = text + 1);
    OTHER(c.scheme.kind = TLS_PSS);
    OTHER(c.scheme.curve = TLS_KEY_P384);
    OTHER(c.scheme.salt = 32);
    OTHER(c.scheme.salt = -1);
    OTHER(h = hash[1]);
    OTHER(c.signature.p++);
    OTHER(c.signature.n--);
    /* The same bytes in a row, cut in other places. */
    OTHER((k.size = 96, h = hash[1], c.signature.p--, c.signature.n++));
    OTHER((c.scheme.hash = 48, c.signature.p += 16, c.signature.n -= 16));
#undef OTHER
    for (unsigned i = 0; i < n; ++i)
        for (unsigned j = 0; j < i; ++j)
            CHECK(memcmp(seen[i], seen[j], MARK));
}

static void store(void)
{
    CHECK_EQ(tls_root_count, 43);
    for (unsigned i = 0; i < tls_root_count; ++i) {
        const tls_root_t *r = &tls_roots[i];
        CHECK(r->subject_size > 2 && r->subject[0] == 0x30);
        if (r->type == TLS_KEY_RSA)
            CHECK(r->key_size >= 256 && r->key_size <= 512 && (r->key[0] & 0x80));
        else
            CHECK(r->key[0] == 4 && r->key_size == (r->type == TLS_KEY_P256 ? 65 : 97));
    }
}

static void names(void)
{
    uint8_t ip[16];
    CHECK_EQ(tls_host("example.com", ip), 0);
    CHECK_EQ(tls_host("a-b.c0.example", ip), 0);
    CHECK_EQ(tls_host("10.0.0.1", ip), 4);
    CHECK(!memcmp(ip, "\x0a\x00\x00\x01", 4));
    CHECK_EQ(tls_host("::1", ip), 16);
    CHECK(!memcmp(ip, "\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\1", 16));
    CHECK_EQ(tls_host("fe80::", ip), 16);
    CHECK_EQ(tls_host("::", ip), 16);
    CHECK_EQ(tls_host("1:2:3:4:5:6:7:8", ip), 16);
    CHECK(!memcmp(ip, "\0\1\0\2\0\3\0\4\0\5\0\6\0\7\0\x08", 16));
    CHECK(tls_host("1:2:3:4:5:6:7:8:9", ip) < 0);
    CHECK(tls_host("1::2::3", ip) < 0);
    CHECK(tls_host("1:2:3:4:5:6:7::8", ip) < 0);
    CHECK(tls_host("12345::", ip) < 0);
    CHECK(tls_host(":1", ip) < 0);
    CHECK(tls_host("1:", ip) < 0);
    CHECK(tls_host("256.0.0.1", ip) < 0);
    CHECK(tls_host("01.2.3.4", ip) < 0);
    CHECK(tls_host("1.2.3", ip) < 0);
    CHECK(tls_host("1.2.3.4.5", ip) < 0);
    CHECK(tls_host("Example.com", ip) < 0);
    CHECK(tls_host("a..b", ip) < 0);
    CHECK(tls_host(".a", ip) < 0);
    CHECK(tls_host("a.", ip) < 0);
    CHECK(tls_host("", ip) < 0);
    CHECK(tls_host("a_b.example", ip) < 0);

    tls_scheme_t s;
    CHECK(tls_scheme(0x0804, true, &s) && s.kind == TLS_PSS && s.hash == 32 && s.salt == 32);
    CHECK(tls_scheme(0x0806, false, &s) && s.kind == TLS_PSS && s.hash == 64);
    CHECK(tls_scheme(0x0503, true, &s) && s.kind == TLS_ECDSA && s.curve == TLS_KEY_P384);
    CHECK(tls_scheme(0x0403, false, &s) && s.kind == TLS_ECDSA && !s.curve);
    CHECK(tls_scheme(0x0601, false, &s) && s.kind == TLS_PKCS1 && s.hash == 64);
    CHECK(!tls_scheme(0x0401, true, &s));
    CHECK(!tls_scheme(0x0603, true, &s));
    CHECK(!tls_scheme(0x0807, true, &s));
    CHECK(!tls_scheme(0x0201, false, &s));
    CHECK(!tls_scheme(0x0809, true, &s));
}

/* PEM text of a key from OpenSSL, written by one of the calls below. */
enum { PKCS8, TRADITIONAL, PKCS8_LOCKED, TRADITIONAL_LOCKED };
static int pem_key(EVP_PKEY *key, int form, uint8_t *out, size_t room)
{
    BIO *b = BIO_new(BIO_s_mem());
    REQUIRE(b);
    const EVP_CIPHER *aes = EVP_aes_128_cbc();
    unsigned char pass[] = "secret";
    int ok = form == PKCS8                ? PEM_write_bio_PrivateKey(b, key, NULL, NULL, 0, NULL, NULL)
             : form == TRADITIONAL        ? PEM_write_bio_PrivateKey_traditional(b, key, NULL, NULL, 0, NULL, NULL)
             : form == PKCS8_LOCKED       ? PEM_write_bio_PKCS8PrivateKey(b, key, aes, (char *)pass, 6, NULL, NULL)
                                          : PEM_write_bio_PrivateKey_traditional(b, key, aes, pass, 6, NULL, NULL);
    REQUIRE(ok);
    int n = BIO_read(b, out, (int)room);
    BIO_free(b);
    REQUIRE(n > 0);
    return n;
}

static int der_of(const char *text, const char *label, uint8_t *buffer)
{
    size_t n = strlen(text);
    memcpy(buffer, text, n);
    return tls_pem(buffer, n, label);
}

/* Client keys for mutual TLS: the PEM forms OpenSSL writes, encrypted
 * ones refused by name, and the pairing with a certificate. */
static void keys(void)
{
    chain_spec_t spec = server(NULL);
    spec.bits = 2048;
    chain_cert_t rsa, ec, other;
    REQUIRE(chain_make(&rsa, &spec, &root));
    spec.bits = 0;
    REQUIRE(chain_make(&ec, &spec, &ca));
    REQUIRE(chain_make(&other, &spec, &ca));
    static uint8_t text[8192];
    const chain_cert_t *certs[] = {&rsa, &ec};
    for (unsigned k = 0; k < 2; ++k) {
        const chain_cert_t *c = certs[k];
        for (int form = PKCS8; form <= TRADITIONAL; ++form) {
            int n = pem_key(c->key, form, text, sizeof text);
            const char *label = form == PKCS8 ? "PRIVATE KEY" : k ? "EC PRIVATE KEY" : "RSA PRIVATE KEY";
            CHECK(strstr((char *)text, label));
            int der = tls_pem(text, (size_t)n, NULL);
            tls_private_t key = {0};
            CHECK(der > 0 && tls_private_read(text, (size_t)der, &key) == 0);
            CHECK(key.type == (k ? TLS_KEY_P256 : TLS_KEY_RSA));
            CHECK(tls_private_matches(&key, c->der, c->size));
            CHECK(!tls_private_matches(&key, certs[!k]->der, certs[!k]->size));
            if (k)
                CHECK(!tls_private_matches(&key, other.der, other.size));
            /* Truncated DER. */
            CHECK(tls_private_read(text, (size_t)der - 1, &key) == TLS_PEM_BAD);
            CHECK(tls_private_read(text, 16, &key) == TLS_PEM_BAD);
        }
        for (int form = PKCS8_LOCKED; form <= TRADITIONAL_LOCKED; ++form) {
            int n = pem_key(c->key, form, text, sizeof text);
            CHECK(tls_pem(text, (size_t)n, NULL) == TLS_PEM_ENCRYPTED);
        }
        /* An EncryptedPrivateKeyInfo given as DER. */
        BIO *b = BIO_new(BIO_s_mem());
        REQUIRE(b && i2d_PKCS8PrivateKey_bio(b, c->key, EVP_aes_128_cbc(), NULL, 0, NULL, (void *)"secret"));
        int n = BIO_read(b, text, sizeof text);
        BIO_free(b);
        tls_private_t key = {0};
        CHECK(n > 0 && tls_private_read(text, (size_t)n, &key) == TLS_PEM_ENCRYPTED);
    }

    /* A certificate in PEM, after other text and another block. */
    BIO *b = BIO_new(BIO_s_mem());
    REQUIRE(b && BIO_puts(b, "Issuer of the test hosts\n") > 0 && PEM_write_bio_PrivateKey(b, ec.key, NULL, NULL, 0, NULL, NULL) &&
            PEM_write_bio_X509(b, root.cert));
    int n = BIO_read(b, text, sizeof text);
    BIO_free(b);
    static uint8_t copy[8192];
    memcpy(copy, text, (size_t)n);
    CHECK(tls_pem(copy, (size_t)n, "CERTIFICATE") == (int)root.size && !memcmp(copy, root.der, root.size));
    memcpy(copy, text, (size_t)n);
    CHECK(tls_pem(copy, (size_t)n, NULL) > 0);
    memcpy(copy, text, (size_t)n);
    CHECK(tls_pem(copy, (size_t)n, "X509 CRL") == TLS_PEM_NONE);

    /* Base64 that does not decode. */
    static const char *const bad[] = {
        "-----BEGIN CERTIFICATE-----\nMIIB*AAA\n-----END CERTIFICATE-----\n",
        "-----BEGIN CERTIFICATE-----\nMII\n-----END CERTIFICATE-----\n",
        "-----BEGIN CERTIFICATE-----\nMA==MA==\n-----END CERTIFICATE-----\n",
        "-----BEGIN CERTIFICATE-----\nM===\n-----END CERTIFICATE-----\n",
        "-----BEGIN CERTIFICATE-----\n\n-----END CERTIFICATE-----\n",
        "-----BEGIN CERTIFICATE-----\nMAA=\n",
        "-----BEGIN CERTIFICATE",
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i)
        CHECK(der_of(bad[i], "CERTIFICATE", copy) == TLS_PEM_BAD);
    CHECK(der_of("-----BEGIN CERTIFICATE-----\n M A\tA=\r\n-----END CERTIFICATE-----\n", "CERTIFICATE", copy) == 2 &&
          copy[0] == 0x30 && copy[1] == 0);
    CHECK(der_of("no PEM here", NULL, copy) == TLS_PEM_NONE);
    chain_free(&rsa);
    chain_free(&ec);
    chain_free(&other);
}

int main(void)
{
    now = time(NULL);
    chain_spec_t spec = authority("SumiOS test root");
    REQUIRE(chain_make(&root, &spec, NULL));
    spec = authority("SumiOS test CA");
    spec.bits = 0;
    REQUIRE(chain_make(&ca, &spec, NULL));
    names();
    store();
    marks();
    services();
    remembering();
    hierarchy();
    path_lengths();
    leaves();
    issuers();
    keys();
    chain_free(&root);
    chain_free(&ca);
    if (!test_failures)
        printf("Certificate paths pass: %lu signatures in %lu steps\n", checks, steps);
    TEST_END();
}
