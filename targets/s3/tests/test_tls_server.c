/* The TLS 1.3 server against OpenSSL: libssl clients in memory for every
 * suite, group, retry and compatibility mode, flights that are cut,
 * damaged or sealed again with the client's keys from its key log, a
 * fuzz run over the ClientHello parser, and openssl s_client over
 * 127.0.0.1. The identity comes from tools/portal/portal-tls.sh, run
 * into the build directory, as a user makes it for the release. */
#include "test.h"
#include "tls_chain.h"
#include "../tls/server.c"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef SCRATCH
#define SCRATCH "build/host/tls_server"
#endif

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

extern char **environ;
enum { WHOLE = 1 << 20 };
static const char HOST[] = "sumi.local";
static bool have_openssl;
static unsigned connections, refusals, max_polls;

/* The release identity: PEM files as the card holds them, decoded in place. */
static uint8_t cert_text[4096], key_text[4096];
static tls_identity_t identity;
static X509 *portal;

static size_t read_file(const char *path, uint8_t *out, size_t room)
{
    FILE *f = fopen(path, "rb");
    REQUIRE(f);
    size_t n = fread(out, 1, room, f);
    REQUIRE(n < room && feof(f));
    fclose(f);
    return n;
}

static size_t bio_text(BIO *b, uint8_t *out, size_t room)
{
    char *p;
    long n = BIO_get_mem_data(b, &p);
    REQUIRE(n > 0 && (size_t)n < room);
    memcpy(out, p, (size_t)n);
    BIO_free(b);
    return (size_t)n;
}

static chain_spec_t leaf_spec(void)
{
    return (chain_spec_t){.name = HOST, .san = "DNS:sumi.local,DNS:sumi-2.local",
                          .usage = "critical,digitalSignature", .purpose = "serverAuth",
                          .basic = "critical,CA:FALSE", .from = time(NULL) - 60, .until = time(NULL) + 86400};
}

/* Made by the release script when the openssl command is there, else by
 * the same steps through the library. */
static void make_identity(void)
{
    size_t cert_size, key_size;
    if (have_openssl) {
        REQUIRE(system("rm -rf '" SCRATCH "' && mkdir -p '" SCRATCH "'") == 0);
        REQUIRE(system("sh tools/portal/portal-tls.sh '" SCRATCH "/card' >/dev/null") == 0);
        cert_size = read_file(SCRATCH "/card/accounts/portal.crt", cert_text, sizeof cert_text);
        key_size = read_file(SCRATCH "/card/accounts/portal.key", key_text, sizeof key_text);
    } else {
        chain_cert_t c;
        chain_spec_t spec = leaf_spec();
        REQUIRE(chain_make(&c, &spec, NULL));
        BIO *b = BIO_new(BIO_s_mem());
        REQUIRE(PEM_write_bio_X509(b, c.cert));
        cert_size = bio_text(b, cert_text, sizeof cert_text);
        b = BIO_new(BIO_s_mem());
        REQUIRE(PEM_write_bio_PrivateKey(b, c.key, NULL, NULL, 0, NULL, NULL));
        key_size = bio_text(b, key_text, sizeof key_text);
        chain_free(&c);
    }
    BIO *b = BIO_new_mem_buf(cert_text, (int)cert_size);
    portal = PEM_read_bio_X509(b, NULL, NULL, NULL);
    BIO_free(b);
    REQUIRE(portal);
    CHECK_EQ(tls_identity_pem(&identity, cert_text, cert_size, key_text, key_size), TLS_IDENTITY_OK);
    REQUIRE(identity.cert && identity.key);
}

/* Every key form OpenSSL writes, and what must be refused. */
static void identity_forms(void)
{
    static uint8_t cert[4096], key[4096];
    chain_cert_t ec, other, rsa, p384;
    chain_spec_t spec = leaf_spec(), r = spec, p = spec;
    r.bits = 2048;
    p.curve = 384;
    REQUIRE(chain_make(&ec, &spec, NULL) && chain_make(&other, &spec, NULL));
    REQUIRE(chain_make(&rsa, &r, NULL) && chain_make(&p384, &p, NULL));
    tls_identity_t id;
    unsigned char *q;

    /* DER: SEC1 and PKCS#8. */
    q = key;
    int sec1 = i2d_PrivateKey(ec.key, &q);
    REQUIRE(sec1 > 0);
    CHECK_EQ(tls_identity_der(&id, ec.der, ec.size, key, (size_t)sec1), TLS_IDENTITY_OK);
    PKCS8_PRIV_KEY_INFO *info = EVP_PKEY2PKCS8(ec.key);
    q = key;
    int pkcs8 = i2d_PKCS8_PRIV_KEY_INFO(info, &q);
    PKCS8_PRIV_KEY_INFO_free(info);
    REQUIRE(pkcs8 > 0);
    CHECK_EQ(tls_identity_der(&id, ec.der, ec.size, key, (size_t)pkcs8), TLS_IDENTITY_OK);
    CHECK_EQ(tls_identity_der(&id, other.der, other.size, key, (size_t)pkcs8), TLS_IDENTITY_MISMATCH);
    CHECK_EQ(tls_identity_der(&id, ec.der, ec.size - 1, key, (size_t)pkcs8), TLS_IDENTITY_CERT);
    CHECK_EQ(tls_identity_der(&id, ec.der, ec.size, key, (size_t)pkcs8 - 1), TLS_IDENTITY_KEY);
    CHECK_EQ(tls_identity_der(&id, ec.der, ec.size, NULL, 0), TLS_IDENTITY_KEY);
    CHECK_EQ(tls_identity_der(&id, NULL, 0, key, (size_t)pkcs8), TLS_IDENTITY_CERT);
    CHECK(!id.cert && !id.key);
    /* A SEC1 key that carries the public half of another key. */
    q = key;
    sec1 = i2d_PrivateKey(ec.key, &q);
    uint8_t point[65];
    size_t point_size = 0;
    REQUIRE(EVP_PKEY_get_octet_string_param(other.key, "pub", point, sizeof point, &point_size) &&
            point_size == 65);
    uint8_t *at = NULL;
    for (int i = 2; i + 65 <= sec1; ++i)
        if (key[i] == 4 && key[i - 1] == 0 && key[i - 2] == 66)
            at = key + i;
    REQUIRE(at);
    memcpy(at, point, 65);
    CHECK_EQ(tls_identity_der(&id, ec.der, ec.size, key, (size_t)sec1), TLS_IDENTITY_MISMATCH);

    /* PEM: PKCS#8, SEC1, both encrypted, and certificates of other key types. */
    struct {
        chain_cert_t *c;
        int form, want;
    } cases[] = {
        {&ec, 0, TLS_IDENTITY_OK},        {&ec, 1, TLS_IDENTITY_OK},    {&ec, 2, TLS_IDENTITY_ENCRYPTED},
        {&ec, 3, TLS_IDENTITY_ENCRYPTED}, {&rsa, 0, TLS_IDENTITY_CERT}, {&p384, 0, TLS_IDENTITY_CERT},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; ++i) {
        BIO *b = BIO_new(BIO_s_mem());
        REQUIRE(PEM_write_bio_X509(b, cases[i].c->cert));
        size_t cert_size = bio_text(b, cert, sizeof cert);
        b = BIO_new(BIO_s_mem());
        EVP_PKEY *k = cases[i].c->key;
        switch (cases[i].form) {
        case 0: REQUIRE(PEM_write_bio_PrivateKey(b, k, NULL, NULL, 0, NULL, NULL)); break;
        case 1: REQUIRE(PEM_write_bio_PrivateKey_traditional(b, k, NULL, NULL, 0, NULL, NULL)); break;
        case 2: REQUIRE(PEM_write_bio_PKCS8PrivateKey(b, k, EVP_aes_128_cbc(), "pw", 2, NULL, NULL)); break;
        default:
            REQUIRE(PEM_write_bio_PrivateKey_traditional(b, k, EVP_aes_128_cbc(), (unsigned char *)"pw", 2, NULL,
                                                         NULL));
        }
        size_t key_size = bio_text(b, key, sizeof key);
        CHECK_EQ(tls_identity_pem(&id, cert, cert_size, key, key_size), cases[i].want);
    }
    /* An RSA key with a P-256 certificate, and text that is no PEM. */
    BIO *b = BIO_new(BIO_s_mem());
    REQUIRE(PEM_write_bio_X509(b, ec.cert));
    size_t cert_size = bio_text(b, cert, sizeof cert);
    b = BIO_new(BIO_s_mem());
    REQUIRE(PEM_write_bio_PrivateKey(b, rsa.key, NULL, NULL, 0, NULL, NULL));
    size_t key_size = bio_text(b, key, sizeof key);
    static uint8_t cert_copy[4096], key_copy[4096];
    memcpy(cert_copy, cert, cert_size);
    memcpy(key_copy, key, key_size);
    CHECK_EQ(tls_identity_pem(&id, cert, cert_size, key, key_size), TLS_IDENTITY_KEY);
    uint8_t none[] = "none";
    memcpy(cert, cert_copy, cert_size); /* decoded in place by the call before */
    CHECK_EQ(tls_identity_pem(&id, cert, cert_size, none, 4), TLS_IDENTITY_KEY);
    CHECK_EQ(tls_identity_pem(&id, none, 4, key_copy, key_size), TLS_IDENTITY_CERT);
    chain_free(&ec);
    chain_free(&other);
    chain_free(&rsa);
    chain_free(&p384);

    /* The hedged nonce: fixed by seed, key and hash, changed by each. */
    uint8_t seed[32] = {1}, d[32] = {2}, hash[32] = {3}, k1[32], k2[32];
    REQUIRE(tls_ecdsa_nonce(seed, d, hash, 32, k1) && tls_ecdsa_nonce(seed, d, hash, 32, k2));
    CHECK(!memcmp(k1, k2, 32));
    seed[0] = 9;
    REQUIRE(tls_ecdsa_nonce(seed, d, hash, 32, k2));
    CHECK(memcmp(k1, k2, 32));
    seed[0] = 1;
    d[0] = 9;
    REQUIRE(tls_ecdsa_nonce(seed, d, hash, 32, k2));
    CHECK(memcmp(k1, k2, 32));
    d[0] = 2;
    hash[0] = 9;
    REQUIRE(tls_ecdsa_nonce(seed, d, hash, 32, k2));
    CHECK(memcmp(k1, k2, 32));
}

/* Application data the server received. */
typedef struct {
    uint8_t data[1 << 17];
    size_t size;
} sink_t;
static sink_t sink;

static bool collect(void *context, const uint8_t *p, size_t n)
{
    sink_t *s = context;
    if (n > sizeof s->data - s->size)
        return false;
    memcpy(s->data + s->size, p, n);
    s->size += n;
    return true;
}

/* The client's secrets from its key log. */
typedef struct {
    uint8_t client_hs[32], server_hs[32], client_ap[32], server_ap[32];
} secrets_t;
static secrets_t keylog;

static void log_line(const SSL *ssl, const char *line)
{
    (void)ssl;
    static const struct {
        const char *label;
        size_t offset;
    } labels[] = {
        {"CLIENT_HANDSHAKE_TRAFFIC_SECRET ", offsetof(secrets_t, client_hs)},
        {"SERVER_HANDSHAKE_TRAFFIC_SECRET ", offsetof(secrets_t, server_hs)},
        {"CLIENT_TRAFFIC_SECRET_0 ", offsetof(secrets_t, client_ap)},
        {"SERVER_TRAFFIC_SECRET_0 ", offsetof(secrets_t, server_ap)},
    };
    for (size_t i = 0; i < sizeof labels / sizeof *labels; ++i) {
        size_t n = strlen(labels[i].label);
        if (strncmp(line, labels[i].label, n))
            continue;
        const char *hex = strchr(line + n, ' ');
        REQUIRE(hex && strlen(hex + 1) == 64);
        uint8_t *out = (uint8_t *)&keylog + labels[i].offset;
        for (unsigned j = 0; j < 32; ++j) {
            unsigned v;
            REQUIRE(sscanf(hex + 1 + 2 * j, "%2x", &v) == 1);
            out[j] = (uint8_t)v;
        }
    }
}

/* A libssl client in memory. */
typedef struct {
    const char *suites, *groups, *sigalgs;
    const uint8_t *alpn; /* wire form */
    size_t alpn_size;
    bool no_compat, tls12;
} options_t;

typedef struct {
    SSL_CTX *ctx;
    SSL *ssl;
    BIO *in, *out; /* what the client reads and what it writes */
} peer_t;

static void client_open(peer_t *c, const options_t *o)
{
    memset(c, 0, sizeof *c);
    c->ctx = SSL_CTX_new(TLS_client_method());
    REQUIRE(c->ctx);
    REQUIRE(SSL_CTX_set_min_proto_version(c->ctx, o->tls12 ? TLS1_2_VERSION : TLS1_3_VERSION));
    REQUIRE(SSL_CTX_set_max_proto_version(c->ctx, o->tls12 ? TLS1_2_VERSION : TLS1_3_VERSION));
    if (!o->tls12)
        REQUIRE(SSL_CTX_set_ciphersuites(
            c->ctx, o->suites ? o->suites : "TLS_AES_128_GCM_SHA256:TLS_CHACHA20_POLY1305_SHA256"));
    REQUIRE(SSL_CTX_set1_groups_list(c->ctx, o->groups ? o->groups : "X25519:P-256"));
    if (o->sigalgs)
        REQUIRE(SSL_CTX_set1_sigalgs_list(c->ctx, o->sigalgs));
    REQUIRE(X509_STORE_add_cert(SSL_CTX_get_cert_store(c->ctx), portal));
    SSL_CTX_set_verify(c->ctx, SSL_VERIFY_PEER, NULL);
    SSL_CTX_set_keylog_callback(c->ctx, log_line);
    if (o->no_compat)
        SSL_CTX_clear_options(c->ctx, SSL_OP_ENABLE_MIDDLEBOX_COMPAT);
    c->ssl = SSL_new(c->ctx);
    REQUIRE(c->ssl);
    REQUIRE(X509_VERIFY_PARAM_set1_host(SSL_get0_param(c->ssl), HOST, 0));
    REQUIRE(SSL_set_tlsext_host_name(c->ssl, HOST));
    if (o->alpn)
        REQUIRE(!SSL_set_alpn_protos(c->ssl, o->alpn, (unsigned)o->alpn_size));
    c->in = BIO_new(BIO_s_mem());
    c->out = BIO_new(BIO_s_mem());
    REQUIRE(c->in && c->out);
    SSL_set_bio(c->ssl, c->in, c->out);
    SSL_set_connect_state(c->ssl);
}

static void client_close(peer_t *c)
{
    SSL_free(c->ssl);
    SSL_CTX_free(c->ctx);
    memset(c, 0, sizeof *c);
}

static size_t take(BIO *b, uint8_t *out, size_t room)
{
    size_t size = 0;
    for (int n; size < room && (n = BIO_read(b, out + size, (int)(room - size))) > 0;)
        size += (size_t)n;
    REQUIRE(!BIO_ctrl_pending(b));
    return size;
}

/* The server under test, what it sent and how many polls it took. */
static tls_server_t server, saved;
static uint8_t said[1 << 15];
static size_t said_size;
static unsigned polls;

/* Runs the server until it has nothing to do. Its output goes to said
 * and to to, if set. -1 once it failed. */
static int pump(tls_server_t *s, BIO *to)
{
    uint8_t out[TLS_SEND];
    for (unsigned i = 0; i < 1000000; ++i) {
        int n = tls_server_poll(s, out);
        ++polls;
        if (n < 0)
            return -1;
        REQUIRE(n <= TLS_SEND);
        if (n) {
            REQUIRE(said_size + (size_t)n <= sizeof said);
            memcpy(said + said_size, out, (size_t)n);
            said_size += (size_t)n;
            if (to)
                REQUIRE(BIO_write(to, out, n) == n);
        } else if (!tls_server_busy(s)) {
            return 0;
        }
    }
    REQUIRE(false);
    return -1;
}

static int feed(tls_server_t *s, const uint8_t *p, size_t n, size_t chunk, BIO *to)
{
    for (size_t at = 0; at < n;) {
        if (pump(s, to) < 0)
            return -1;
        size_t m = n - at < chunk ? n - at : chunk;
        int used = tls_server_read(s, p + at, m, collect, &sink);
        if (used < 0) {
            pump(s, to);
            return -1;
        }
        at += (size_t)used;
    }
    return pump(s, to);
}

static void begin(tls_server_t *s)
{
    uint8_t random[64];
    REQUIRE(RAND_bytes(random, sizeof random) == 1);
    REQUIRE(tls_server_begin(s, &identity, random));
    said_size = 0;
    sink.size = 0;
}

/* Client flights as sent: the ClientHello, and after the server's flight
 * the client's Finished with its ChangeCipherSpec, if any. */
static uint8_t flights[4][1 << 14];
static size_t flight_size[4], flight_count, said_before_finished;

static bool handshake(peer_t *c, tls_server_t *s, size_t chunk)
{
    static uint8_t buffer[1 << 16];
    flight_count = 0;
    polls = 0;
    for (unsigned turn = 0; turn < 8; ++turn) {
        int r = SSL_do_handshake(c->ssl);
        if (r != 1 && SSL_get_error(c->ssl, r) != SSL_ERROR_WANT_READ)
            return false;
        size_t size = take(c->out, buffer, sizeof buffer);
        if (size && flight_count < 4) {
            memcpy(flights[flight_count], buffer, size);
            flight_size[flight_count++] = size;
        }
        if (r == 1 && size) {
            saved = *s; /* just before the client's Finished */
            said_before_finished = said_size;
        }
        if (feed(s, buffer, size, chunk, c->in) < 0)
            return false;
        if (r == 1 && s->phase == TLS_ACTIVE && !BIO_ctrl_pending(c->in)) {
            if (polls > max_polls)
                max_polls = polls;
            return true;
        }
    }
    return false;
}

/* Data both ways, a KeyUpdate the client asks to be answered, then
 * close_notify from the client and from the server. */
static bool exchange(peer_t *c, tls_server_t *s)
{
    static uint8_t text[20000], back[20000], buffer[1 << 16];
    uint8_t out[TLS_SEND];
    REQUIRE(RAND_bytes(text, sizeof text) == 1);
    sink.size = 0;
    if (SSL_write(c->ssl, text, sizeof text) != (int)sizeof text)
        return false;
    size_t size = take(c->out, buffer, sizeof buffer);
    if (feed(s, buffer, size, WHOLE, c->in) < 0 || sink.size != sizeof text || memcmp(sink.data, text, sizeof text))
        return false;
    for (size_t at = 0; at < sizeof text;) {
        size_t m = sizeof text - at < TLS_DATA ? sizeof text - at : TLS_DATA;
        int n = tls_server_write(s, text + at, m, out);
        if (n != (int)m + 22 || BIO_write(c->in, out, n) != n)
            return false;
        at += m;
    }
    for (size_t got = 0; got < sizeof text;) {
        int n = SSL_read(c->ssl, back + got, (int)(sizeof back - got));
        if (n <= 0)
            return false;
        got += (size_t)n;
    }
    if (memcmp(back, text, sizeof text))
        return false;
    /* KeyUpdate: the server follows and answers before its next record. */
    if (!SSL_key_update(c->ssl, SSL_KEY_UPDATE_REQUESTED) || SSL_write(c->ssl, "ping", 4) != 4)
        return false;
    size = take(c->out, buffer, sizeof buffer);
    sink.size = 0;
    if (feed(s, buffer, size, WHOLE, c->in) < 0 || sink.size != 4 || memcmp(sink.data, "ping", 4))
        return false;
    int n = tls_server_write(s, (const uint8_t *)"pong", 4, out);
    if (n <= 0 || BIO_write(c->in, out, n) != n || SSL_read(c->ssl, back, sizeof back) != 4 ||
        memcmp(back, "pong", 4))
        return false;
    /* close_notify both ways. */
    if (SSL_shutdown(c->ssl) != 0)
        return false;
    size = take(c->out, buffer, sizeof buffer);
    if (feed(s, buffer, size, WHOLE, c->in) < 0 || s->phase != TLS_DONE)
        return false;
    n = tls_server_close(s, out);
    if (n <= 0 || BIO_write(c->in, out, n) != n || SSL_shutdown(c->ssl) != 1)
        return false;
    return s->phase == TLS_CLOSED;
}

static const uint8_t ALPN_BOTH[] = "\x02h2\x08http/1.1";
static const uint8_t ALPN_H2[] = "\x02h2";

/* Every suite, group, retry, compatibility mode and ALPN choice. */
static void matrix(void)
{
    static const char *suites[] = {"TLS_AES_128_GCM_SHA256", "TLS_CHACHA20_POLY1305_SHA256",
                                   "TLS_AES_256_GCM_SHA384:TLS_CHACHA20_POLY1305_SHA256"};
    static const struct {
        const char *list;
        unsigned group, hellos;
    } groups[] = {
        {"X25519", X25519, 1},       {"P-256", P256, 1},        {"P-384:X25519", X25519, 2},
        {"P-384:P-256", P256, 2},    {"P-256:X25519", P256, 1},
    };
    static const size_t chunks[] = {WHOLE, 1, 7, 300};
    unsigned run = 0;
    for (size_t i = 0; i < 3; ++i)
        for (size_t g = 0; g < 5; ++g)
            for (unsigned mode = 0; mode < 4; ++mode) {
                options_t o = {.suites = suites[i], .groups = groups[g].list, .no_compat = mode & 1};
                if (mode & 2) {
                    o.alpn = ALPN_BOTH;
                    o.alpn_size = sizeof ALPN_BOTH - 1;
                }
                peer_t c;
                client_open(&c, &o);
                begin(&server);
                bool ok = handshake(&c, &server, chunks[run++ % 4]);
                CHECK(ok);
                if (ok) {
                    const unsigned char *alpn;
                    unsigned alpn_size;
                    SSL_get0_alpn_selected(c.ssl, &alpn, &alpn_size);
                    CHECK(SSL_get_verify_result(c.ssl) == X509_V_OK);
                    CHECK_EQ(server.group, groups[g].group);
                    CHECK_EQ(server.hellos, groups[g].hellos);
                    CHECK_EQ(server.suite, i == 0 ? AES128 : CHACHA);
                    CHECK_EQ(server.compat, !(mode & 1));
                    CHECK(mode & 2 ? alpn_size == 8 && !memcmp(alpn, "http/1.1", 8) : !alpn_size);
                    bool done = exchange(&c, &server);
                    CHECK(done);
                    connections += done;
                }
                client_close(&c);
            }
}

/* A connection the server refuses, with the alert it sends in the clear. */
static void refused(const options_t *o, unsigned alert)
{
    peer_t c;
    client_open(&c, o);
    begin(&server);
    CHECK(!handshake(&c, &server, WHOLE));
    CHECK_EQ(server.phase, TLS_FAILED);
    CHECK_EQ(said_size, 7);
    CHECK(said_size == 7 && !memcmp(said, "\x15\x03\x03\x00\x02\x02", 6) && said[6] == alert);
    uint8_t out[TLS_SEND];
    CHECK_EQ(tls_server_poll(&server, out), -1);
    client_close(&c);
    ++refusals;
}

static void refusals_in_hello(void)
{
    refused(&(options_t){.suites = "TLS_AES_256_GCM_SHA384"}, A_HANDSHAKE);
    refused(&(options_t){.tls12 = true}, A_VERSION);
    refused(&(options_t){.groups = "P-384"}, A_HANDSHAKE);
    refused(&(options_t){.groups = "P-521:X448"}, A_HANDSHAKE);
    refused(&(options_t){.sigalgs = "ECDSA+SHA384:rsa_pss_rsae_sha256"}, A_HANDSHAKE);
    refused(&(options_t){.alpn = ALPN_H2, .alpn_size = sizeof ALPN_H2 - 1}, A_ALPN);
    /* Plain HTTP to the TLS port. */
    begin(&server);
    static const char get[] = "GET / HTTP/1.1\r\nHost: sumi.local\r\n\r\n";
    CHECK(feed(&server, (const uint8_t *)get, sizeof get - 1, WHOLE, NULL) < 0);
    CHECK(said_size == 7 && said[6] == A_UNEXPECTED);
    ++refusals;
}

/* Keys of one direction from a secret in the key log. */
static tls_traffic_t keys(const uint8_t secret[32], unsigned cipher)
{
    tls_traffic_t k;
    tls_traffic13(32, cipher, &k, secret);
    return k;
}

/* The alert in one sealed record from the server, read with its keys. */
static int sealed_alert(const uint8_t *p, size_t n, tls_traffic_t k, unsigned cipher)
{
    uint8_t body[64];
    if (n < 5)
        return -1;
    unsigned type = p[0], size = word(p + 3);
    if (n != 5 + size || size > sizeof body)
        return -1;
    memcpy(body, p + 5, size);
    if (!tls_record_open(13, cipher, &k, p, body, &type, &size) || type != ALERT || size != 2 || body[0] != 2)
        return -1;
    return body[1];
}

static size_t records(const uint8_t *p, size_t n, size_t at[8])
{
    size_t count = 0;
    for (size_t i = 0; i + 5 <= n && count < 8; i += 5 + word(p + i + 3))
        at[count++] = i;
    return count;
}

/* Back to just before the client's Finished. */
static void rewind_server(void)
{
    server = saved;
    said_size = said_before_finished;
}

static void tampering(void)
{
    static uint8_t copy[1 << 14], plain[16384 + 512], sealed_record[16384 + 512];
    for (unsigned compat = 0; compat < 2; ++compat) {
        peer_t c;
        client_open(&c, &(options_t){.no_compat = !compat});
        begin(&server);
        REQUIRE(handshake(&c, &server, WHOLE) && flight_count == 2);
        unsigned cipher = server.cipher;
        size_t before = said_before_finished;
        secrets_t s = keylog;
        const uint8_t *fin = flights[1];
        size_t fin_size = flight_size[1], at[8], count = records(fin, fin_size, at);
        REQUIRE(count == 1 + compat);
        size_t last = at[count - 1];

        /* Every damaged byte fails, except the ignored minor version of
         * the plain ChangeCipherSpec record. A longer record length makes
         * the server wait for bytes that never come. */
        for (size_t i = 0; i < fin_size; ++i) {
            memcpy(copy, fin, fin_size);
            copy[i] ^= 1;
            rewind_server();
            int r = feed(&server, copy, fin_size, WHOLE, NULL);
            bool ignored = compat && i == 2, longer = false;
            for (size_t k = 0; k < count; ++k)
                longer |= i == at[k] + 3;
            if (ignored)
                CHECK(r == 0 && server.phase == TLS_ACTIVE);
            else
                CHECK((r < 0 && server.phase == TLS_FAILED) || (longer && r == 0 && server.phase == TLS_HANDSHAKE));
        }
        /* Cut anywhere, the server waits. */
        for (size_t cut = 0; cut < fin_size; ++cut) {
            rewind_server();
            CHECK(feed(&server, fin, cut, WHOLE, NULL) == 0 && server.phase == TLS_HANDSHAKE);
        }
        /* A Finished with a wrong verify_data, sealed again with the client's
         * handshake keys: decrypt_error, sealed with the server's application keys. */
        tls_traffic_t client = keys(s.client_hs, cipher);
        unsigned type = fin[last], size = word(fin + last + 3);
        memcpy(copy, fin + last + 5, size);
        REQUIRE(tls_record_open(13, cipher, &client, fin + last, copy, &type, &size));
        REQUIRE(type == HANDSHAKE && size == 36 && copy[0] == FINISHED);
        copy[20] ^= 0x40;
        client = keys(s.client_hs, cipher);
        size_t n = tls_record_seal(13, cipher, &client, HANDSHAKE, copy, 36, sealed_record);
        rewind_server();
        CHECK(feed(&server, sealed_record, n, WHOLE, NULL) < 0);
        CHECK_EQ(sealed_alert(said + before, said_size - before, keys(s.server_ap, cipher), cipher), A_DECRYPT);
        /* Application data before Finished. */
        client = keys(s.client_hs, cipher);
        n = tls_record_seal(13, cipher, &client, APP, (const uint8_t *)"early", 5, sealed_record);
        rewind_server();
        CHECK(feed(&server, sealed_record, n, WHOLE, NULL) < 0);
        CHECK_EQ(sealed_alert(said + before, said_size - before, keys(s.server_ap, cipher), cipher), A_UNEXPECTED);
        /* One more ChangeCipherSpec is dropped too, then Finished works. */
        rewind_server();
        CHECK(feed(&server, (const uint8_t *)"\x14\x03\x03\x00\x01\x01", 6, WHOLE, NULL) == 0);
        CHECK(feed(&server, fin, fin_size, WHOLE, NULL) == 0 && server.phase == TLS_ACTIVE);
        /* A ChangeCipherSpec with another value. */
        rewind_server();
        CHECK(feed(&server, (const uint8_t *)"\x14\x03\x03\x00\x01\x02", 6, WHOLE, NULL) < 0);

        /* After the handshake: renegotiation and other messages the server
         * never takes, oversized records, each answered with a sealed alert. */
        rewind_server();
        REQUIRE(feed(&server, fin, fin_size, WHOLE, NULL) == 0 && server.phase == TLS_ACTIVE);
        static tls_server_t active;
        active = server;
        size_t done = said_size;
        const uint8_t *hello = flights[0] + 5;
        size_t hello_size = 4 + length(hello + 1);
        struct {
            unsigned type;
            const char *data;
            size_t size;
            int alert;
        } after[] = {
            {HANDSHAKE, NULL, 0, A_UNEXPECTED},               /* the ClientHello again: renegotiation */
            {HANDSHAKE, "\x04\0\0\0", 4, A_UNEXPECTED},       /* a NewSessionTicket */
            {HANDSHAKE, "\x18\0\0\x01\x02", 5, A_PARAMETER},  /* a KeyUpdate with a bad value */
            {HANDSHAKE, "\x18\0\0\x02\x00\x00", 6, A_DECODE}, /* a KeyUpdate too long */
            {APP, "", 16385, A_OVERFLOW},                     /* one byte over 2^14 */
            {ALERT, "\x02\x28", 2, -1},                       /* the client's fatal alert */
            {ALERT, "\x01\x00\x00", 3, A_DECODE},
        };
        for (size_t i = 0; i < sizeof after / sizeof *after; ++i) {
            size_t m = after[i].size;
            if (!after[i].data) {
                memcpy(plain, hello, hello_size);
                m = hello_size;
            } else if (after[i].type == APP) {
                memset(plain, 'x', m);
            } else {
                memcpy(plain, after[i].data, m);
            }
            client = keys(s.client_ap, cipher);
            n = tls_record_seal(13, cipher, &client, after[i].type, plain, m, sealed_record);
            server = active;
            said_size = done;
            CHECK(feed(&server, sealed_record, n, WHOLE, NULL) < 0);
            CHECK_EQ(server.phase, TLS_FAILED);
            if (after[i].alert >= 0)
                CHECK_EQ(sealed_alert(said + done, said_size - done, keys(s.server_ap, cipher), cipher),
                         after[i].alert);
            else
                CHECK_EQ(said_size, done);
        }
        /* A header that announces more than 2^14 + 256 bytes. */
        server = active;
        said_size = done;
        CHECK(feed(&server, (const uint8_t *)"\x17\x03\x03\x41\x01", 5, WHOLE, NULL) < 0);
        CHECK_EQ(sealed_alert(said + done, said_size - done, keys(s.server_ap, cipher), cipher), A_OVERFLOW);
        /* A ChangeCipherSpec after Finished. */
        server = active;
        said_size = done;
        CHECK(feed(&server, (const uint8_t *)"\x14\x03\x03\x00\x01\x01", 6, WHOLE, NULL) < 0);
        CHECK_EQ(sealed_alert(said + done, said_size - done, keys(s.server_ap, cipher), cipher), A_UNEXPECTED);
        /* A handshake record in the clear after the keys. */
        server = active;
        said_size = done;
        CHECK(feed(&server, (const uint8_t *)"\x16\x03\x03\x00\x01\x01", 6, WHOLE, NULL) < 0);
        CHECK_EQ(sealed_alert(said + done, said_size - done, keys(s.server_ap, cipher), cipher), A_UNEXPECTED);
        /* Zero-length application data is fine, a full record of 2^14 bytes
         * too, and a record with padding. */
        server = active;
        said_size = done;
        memset(plain, 'y', 16384);
        client = keys(s.client_ap, cipher);
        n = tls_record_seal(13, cipher, &client, APP, plain, 0, sealed_record);
        n += tls_record_seal(13, cipher, &client, APP, plain, 16384, sealed_record + n);
        sink.size = 0;
        CHECK(feed(&server, sealed_record, n, WHOLE, NULL) == 0 && sink.size == 16384);
        memset(plain + 10, 0, 101); /* "y" * 10, the inner type, then 100 zeros */
        plain[10] = APP;
        uint8_t iv[12];
        memcpy(iv, client.iv, 12);
        for (unsigned i = 0; i < 8; ++i)
            iv[11 - i] ^= (uint8_t)(client.sequence >> (8 * i));
        memcpy(sealed_record, "\x17\x03\x03\x00\x7f", 5); /* 111 bytes and the tag */
        memcpy(sealed_record + 5, plain, 111);
        tls_seal(cipher, client.key, iv, sealed_record, 5, sealed_record + 5, 111, sealed_record + 116);
        sink.size = 0;
        CHECK(feed(&server, sealed_record, 132, WHOLE, NULL) == 0 && sink.size == 10);
        client_close(&c);
    }
    /* A ClientHello record over 2^14 bytes in the clear. */
    begin(&server);
    static uint8_t huge[5 + 16385];
    memcpy(huge, "\x16\x03\x01\x40\x01", 5);
    CHECK(feed(&server, huge, sizeof huge, WHOLE, NULL) < 0);
    CHECK(said_size == 7 && said[6] == A_OVERFLOW);
}

/* Two connections at once on one identity, one step each in turn. */
static void two_at_once(void)
{
    static tls_server_t pair[2];
    static uint8_t buffer[1 << 16];
    peer_t c[2];
    for (unsigned i = 0; i < 2; ++i) {
        client_open(&c[i], &(options_t){.groups = i ? "P-256" : "X25519"});
        uint8_t random[64];
        REQUIRE(RAND_bytes(random, sizeof random) == 1);
        REQUIRE(tls_server_begin(&pair[i], &identity, random));
    }
    static uint8_t pending[2][1 << 14];
    size_t pending_size[2] = {0, 0}, pending_at[2] = {0, 0};
    bool done[2] = {false, false}, sent[2] = {false, false};
    uint8_t out[TLS_SEND];
    for (unsigned turn = 0; turn < 1000000 && !(done[0] && done[1]); ++turn) {
        unsigned i = turn % 2;
        if (done[i])
            continue;
        int m = tls_server_poll(&pair[i], out);
        REQUIRE(m >= 0);
        if (m)
            REQUIRE(BIO_write(c[i].in, out, m) == m);
        if (pending_at[i] < pending_size[i]) {
            int n = tls_server_read(&pair[i], pending[i] + pending_at[i], pending_size[i] - pending_at[i],
                                    collect, &sink);
            REQUIRE(n >= 0);
            pending_at[i] += (size_t)n;
            continue;
        }
        if (tls_server_busy(&pair[i]))
            continue;
        int r = SSL_do_handshake(c[i].ssl);
        REQUIRE(r == 1 || SSL_get_error(c[i].ssl, r) == SSL_ERROR_WANT_READ);
        size_t size = take(c[i].out, buffer, sizeof buffer);
        if (size) {
            memcpy(pending[i], buffer, size);
            pending_size[i] = size;
            pending_at[i] = 0;
            sent[i] |= r == 1;
        }
        done[i] = sent[i] && pair[i].phase == TLS_ACTIVE;
    }
    CHECK(done[0] && done[1]);
    for (unsigned i = 0; i < 2; ++i) {
        int n = tls_server_write(&pair[i], (const uint8_t *)"both", 4, out);
        char back[8];
        CHECK(n > 0 && BIO_write(c[i].in, out, n) == n && SSL_read(c[i].ssl, back, sizeof back) == 4);
        tls_server_clear(&pair[i]);
        client_close(&c[i]);
        connections += done[i];
    }
}

/* The ClientHello parser on cut, flipped and random input. */
static uint64_t state = 0x9e3779b97f4a7c15u;
static unsigned next(void)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (unsigned)(state >> 11);
}

typedef struct {
    unsigned refused, accepted, waiting, retries;
} tally_t;

/* Feeds one ClientHello message in one record. */
static void try_hello(const uint8_t *m, size_t n, tally_t *t, bool finish)
{
    static uint8_t wire_record[5 + 16384];
    REQUIRE(n <= 16384);
    memcpy(wire_record, "\x16\x03\x01", 3);
    put(wire_record + 3, (unsigned)n);
    memcpy(wire_record + 5, m, n);
    begin(&server);
    int used = 0;
    for (size_t at = 0; at < 5 + n && used >= 0; at += (size_t)used) {
        used = tls_server_read(&server, wire_record + at, 5 + n - at, collect, &sink);
        if (used == 0)
            break;
    }
    if (used < 0) {
        uint8_t out[TLS_SEND];
        REQUIRE(tls_server_poll(&server, out) == 7 && tls_server_poll(&server, out) == -1);
        ++t->refused;
    } else if (server.job == J_KEYGEN) {
        REQUIRE(server.group == X25519 || server.group == P256);
        REQUIRE(server.suite == AES128 || server.suite == CHACHA);
        ++t->accepted;
        if (finish)
            REQUIRE(pump(&server, NULL) == 0 && server.state == S_FINISHED && said_size > 0);
    } else if (server.out_end) {
        ++t->retries;
    } else {
        REQUIRE(server.phase == TLS_HANDSHAKE);
        ++t->waiting;
    }
    tls_server_clear(&server);
}

static void fuzz(void)
{
    /* A real ClientHello with SNI, ALPN, a session ID and an X25519 share.
     * The signature algorithms are named: each OpenSSL offers more of them,
     * and a flip in one the server has no use for is rightly accepted. */
    peer_t c;
    client_open(&c, &(options_t){.alpn = ALPN_BOTH,
                                 .alpn_size = sizeof ALPN_BOTH - 1,
                                 .sigalgs = "ECDSA+SHA256:ECDSA+SHA384:rsa_pss_rsae_sha256:RSA+SHA256"});
    uint8_t first[4096];
    REQUIRE(SSL_do_handshake(c.ssl) != 1);
    size_t size = take(c.out, first, sizeof first);
    client_close(&c);
    REQUIRE(size > 5 && first[5] == CLIENT_HELLO);
    static uint8_t hello[1 << 14], m[1 << 14];
    size_t n = size - 5;
    memcpy(hello, first + 5, n);
    REQUIRE(4 + length(hello + 1) == n);
    tally_t whole = {0}, cut = {0}, waiting = {0}, flipped = {0}, random = {0};

    try_hello(hello, n, &whole, true);
    CHECK_EQ(whole.accepted, 1);
    /* Each cut with the message length set to match is refused; with the
     * length left whole the server waits for the rest. */
    for (size_t k = 4; k < n; ++k) {
        memcpy(m, hello, k);
        put3(m + 1, (unsigned)(k - 4));
        try_hello(m, k, &cut, false);
    }
    CHECK_EQ(cut.refused, n - 4);
    for (size_t k = 1; k < n; ++k)
        try_hello(hello, k, &waiting, false);
    CHECK_EQ(waiting.waiting, n - 1);
    /* Each byte flipped two ways. */
    for (size_t k = 0; k < n; ++k)
        for (unsigned mask = 1; mask <= 0xff; mask += 0xfe) {
            memcpy(m, hello, n);
            m[k] ^= (uint8_t)mask;
            try_hello(m, n, &flipped, flipped.accepted < 40 && k % 7 == 0);
        }
    CHECK(flipped.refused > n / 2 && flipped.accepted > 0);
    /* Random changes, random lengths, random extensions and random messages. */
    size_t ext = 39 + hello[38];
    ext += 2 + word(hello + ext);
    ext += 1 + hello[ext];
    for (unsigned i = 0; i < 20000; ++i) {
        size_t len = n;
        memcpy(m, hello, n);
        switch (next() % 4) {
        case 0:
            for (unsigned j = 1 + next() % 8; j--;)
                m[next() % n] = (uint8_t)next();
            break;
        case 1:
            len = 4 + next() % (n - 4);
            put3(m + 1, (unsigned)(len - 4));
            m[next() % len] ^= (uint8_t)(1 + next() % 255);
            break;
        case 2:
            len = ext + 2 + next() % 600;
            for (size_t j = ext + 2; j < len; ++j)
                m[j] = (uint8_t)(next() % 4 ? next() % 8 : next());
            put(m + ext, (unsigned)(len - ext - 2));
            put3(m + 1, (unsigned)(len - 4));
            break;
        default:
            len = 4 + next() % 2000;
            for (size_t j = 0; j < len; ++j)
                m[j] = (uint8_t)next();
            m[0] = CLIENT_HELLO;
            put3(m + 1, (unsigned)(len - 4));
        }
        try_hello(m, len, &random, false);
    }
    printf("tls server fuzz: %zu-byte ClientHello, %u cuts refused, %u waiting, %u flips refused, "
           "%u accepted; 20000 random: %u refused, %u accepted, %u retried\n",
           n, cut.refused, waiting.waiting, flipped.refused, flipped.accepted + flipped.retries, random.refused,
           random.accepted, random.retries);
}

/* openssl s_client on 127.0.0.1 asks for a page over TCP. */
static bool s_client(const char *suite, const char *groups, unsigned hellos)
{
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    REQUIRE(listener >= 0);
    struct sockaddr_in at = {.sin_family = AF_INET};
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t at_size = sizeof at;
    REQUIRE(!bind(listener, (struct sockaddr *)&at, sizeof at) && !listen(listener, 1));
    REQUIRE(!getsockname(listener, (struct sockaddr *)&at, &at_size));
    char port[32];
    snprintf(port, sizeof port, "127.0.0.1:%u", (unsigned)ntohs(at.sin_port));
    char *argv[] = {"openssl", "s_client", "-connect", port, "-servername", (char *)HOST, "-verify_hostname",
                    (char *)HOST, "-CAfile", SCRATCH "/card/accounts/portal.crt", "-verify_return_error",
                    "-tls1_3", "-ciphersuites", (char *)suite, "-groups", (char *)groups, "-alpn", "http/1.1",
                    "-quiet", NULL};
    int in[2], out[2];
    REQUIRE(!pipe(in) && !pipe(out));
    posix_spawn_file_actions_t actions;
    REQUIRE(!posix_spawn_file_actions_init(&actions));
    REQUIRE(!posix_spawn_file_actions_adddup2(&actions, in[0], 0));
    REQUIRE(!posix_spawn_file_actions_adddup2(&actions, out[1], 1));
    REQUIRE(!posix_spawn_file_actions_adddup2(&actions, out[1], 2));
    REQUIRE(!posix_spawn_file_actions_addclose(&actions, in[1]));
    REQUIRE(!posix_spawn_file_actions_addclose(&actions, out[0]));
    pid_t pid;
    REQUIRE(!posix_spawnp(&pid, "openssl", &actions, NULL, argv, environ));
    posix_spawn_file_actions_destroy(&actions);
    close(in[0]);
    close(out[1]);
    static const char request[] = "GET / HTTP/1.0\r\nHost: sumi.local\r\n\r\n";
    REQUIRE(write(in[1], request, sizeof request - 1) == (ssize_t)(sizeof request - 1));
    close(in[1]);

    struct pollfd wait = {listener, POLLIN, 0};
    REQUIRE(poll(&wait, 1, 10000) == 1);
    int fd = accept(listener, NULL, NULL);
    REQUIRE(fd >= 0);
    close(listener);
    struct timeval limit = {10, 0};
    REQUIRE(!setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit));
    begin(&server);
    uint8_t buffer[4096], record_out[TLS_SEND];
    bool answered = false, retried = false;
    for (bool failed = false; !failed && !answered;) {
        int n;
        while ((n = tls_server_poll(&server, record_out)) > 0 || (n == 0 && tls_server_busy(&server)))
            if (n > 0)
                REQUIRE(send(fd, record_out, (size_t)n, 0) == n);
        if (n < 0)
            break;
        if (server.phase == TLS_ACTIVE && sink.size >= 4 && !memcmp(sink.data + sink.size - 4, "\r\n\r\n", 4)) {
            char page[200];
            int size = snprintf(page, sizeof page,
                                "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\n\r\nsumi-https %s %s %u\n", suite,
                                groups, (unsigned)server.hellos);
            REQUIRE(size > 0 && (size_t)size < sizeof page);
            retried = server.hellos == hellos;
            n = tls_server_write(&server, (const uint8_t *)page, (size_t)size, record_out);
            REQUIRE(n > 0 && send(fd, record_out, (size_t)n, 0) == n);
            n = tls_server_close(&server, record_out);
            REQUIRE(n > 0 && send(fd, record_out, (size_t)n, 0) == n);
            answered = true;
            break;
        }
        ssize_t got = recv(fd, buffer, sizeof buffer, 0);
        if (got <= 0)
            break;
        for (size_t used = 0; used < (size_t)got && !failed;) {
            int r = tls_server_read(&server, buffer + used, (size_t)got - used, collect, &sink);
            failed = r < 0;
            used += r > 0 ? (size_t)r : 0;
            while ((n = tls_server_poll(&server, record_out)) > 0 || (n == 0 && tls_server_busy(&server)))
                if (n > 0)
                    REQUIRE(send(fd, record_out, (size_t)n, 0) == n);
        }
    }
    close(fd);
    char text[8192];
    size_t size = 0;
    for (ssize_t r; size < sizeof text - 1 && (r = read(out[0], text + size, sizeof text - 1 - size)) > 0;)
        size += (size_t)r;
    text[size] = 0;
    close(out[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    char marker[200];
    snprintf(marker, sizeof marker, "sumi-https %s %s %u", suite, groups, hellos);
    bool ok = answered && retried && strstr(text, marker) && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (!ok)
        printf("openssl s_client %s %s:\n%s\n", suite, groups, text);
    tls_server_clear(&server);
    return ok;
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    have_openssl = system("openssl version >/dev/null 2>&1") == 0;
    make_identity();
    identity_forms();
    matrix();
    refusals_in_hello();
    tampering();
    two_at_once();
    fuzz();
    unsigned external = 0;
    if (have_openssl) {
        static const struct {
            const char *suite, *groups;
            unsigned hellos;
        } runs[] = {
            {"TLS_AES_128_GCM_SHA256", "X25519", 1},       {"TLS_CHACHA20_POLY1305_SHA256", "X25519", 1},
            {"TLS_AES_128_GCM_SHA256", "P-256", 1},        {"TLS_CHACHA20_POLY1305_SHA256", "P-256", 1},
            {"TLS_AES_128_GCM_SHA256", "P-384:X25519", 2}, {"TLS_CHACHA20_POLY1305_SHA256", "P-384:P-256", 2},
        };
        for (size_t i = 0; i < sizeof runs / sizeof *runs; ++i) {
            bool ok = s_client(runs[i].suite, runs[i].groups, runs[i].hellos);
            CHECK(ok);
            external += ok;
        }
    } else {
        printf("skip  openssl s_client: no openssl command\n");
    }
    printf("TLS 1.3 server with OpenSSL: %u connections, %u refused hellos, %u s_client pages, "
           "at most %u polls per handshake\n",
           connections, refusals, external, max_polls);
    X509_free(portal);
    TEST_END();
}
