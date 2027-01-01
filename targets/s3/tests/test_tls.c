/* Full handshakes of the TLS client against OpenSSL: in memory, where
 * every suite, group and signature scheme of both versions runs and the
 * server's flights can be cut, changed and sealed again, and against a
 * local openssl s_server on 127.0.0.1. */
#include "test.h"
#include "tls_chain.h"
#include "../tls/client.c"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <openssl/ssl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

extern char **environ;
enum { DAY = 86400, WHOLE = 1 << 20 };
static const char HOST[] = "tls.example.test";
static int64_t now;
static unsigned handshakes;

/* A root, an EC intermediate, five server leaves, a client CA, four
 * client leaves and a self-signed stranger. */
enum { RSA2048, RSA3072, RSA4096, EC256, EC384, SERVERS };
static chain_cert_t root, mid, servers[SERVERS], client_ca, clients[4], stranger;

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

static uint8_t *find(uint8_t *p, size_t n, const void *what, size_t size)
{
    for (size_t i = 0; i + size <= n; ++i)
        if (!memcmp(p + i, what, size))
            return p + i;
    return NULL;
}

/* OpenSSL as the server, through memory buffers. */
typedef struct {
    int version;
    const char *ciphers, *groups, *sigalgs;
    const chain_cert_t *cert, *extra;
    const chain_cert_t *client_ca; /* ask for a client certificate */
    const char *client_sigalgs;
    bool optional, alpn, no_ems, cookie;
} config_t;

typedef struct {
    SSL_CTX *ctx;
    SSL *ssl;
    BIO *in, *out;
    bool stateless;
} server_t;

static int select_http(SSL *ssl, const unsigned char **out, unsigned char *out_size, const unsigned char *in,
                       unsigned int in_size, void *arg)
{
    (void)ssl;
    (void)arg;
    static const unsigned char http[] = "\x08http/1.1";
    unsigned char *chosen;
    if (SSL_select_next_proto(&chosen, out_size, http, 9, in, in_size) != OPENSSL_NPN_NEGOTIATED)
        return SSL_TLSEXT_ERR_ALERT_FATAL;
    *out = chosen;
    return SSL_TLSEXT_ERR_OK;
}

static int make_cookie(SSL *ssl, unsigned char *cookie, size_t *size)
{
    (void)ssl;
    memset(cookie, 0xc5, 200);
    *size = 200;
    return 1;
}

static int check_cookie(SSL *ssl, const unsigned char *cookie, size_t size)
{
    (void)ssl;
    return size == 200 && cookie[0] == 0xc5 && cookie[199] == 0xc5;
}

static void server_open(server_t *s, const config_t *c)
{
    memset(s, 0, sizeof *s);
    s->ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(s->ctx);
    REQUIRE(SSL_CTX_set_min_proto_version(s->ctx, c->version));
    REQUIRE(SSL_CTX_set_max_proto_version(s->ctx, c->version));
    if (c->version == TLS1_3_VERSION)
        REQUIRE(SSL_CTX_set_ciphersuites(s->ctx, c->ciphers));
    else
        REQUIRE(SSL_CTX_set_cipher_list(s->ctx, c->ciphers));
    REQUIRE(SSL_CTX_set1_groups_list(s->ctx, c->groups));
    if (c->sigalgs)
        REQUIRE(SSL_CTX_set1_sigalgs_list(s->ctx, c->sigalgs));
    REQUIRE(SSL_CTX_use_certificate(s->ctx, c->cert->cert) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey(s->ctx, c->cert->key) == 1);
    if (c->extra)
        REQUIRE(SSL_CTX_add1_chain_cert(s->ctx, c->extra->cert));
    if (c->client_ca) {
        REQUIRE(X509_STORE_add_cert(SSL_CTX_get_cert_store(s->ctx), c->client_ca->cert));
        SSL_CTX_set_verify(s->ctx, SSL_VERIFY_PEER | (c->optional ? 0 : SSL_VERIFY_FAIL_IF_NO_PEER_CERT), NULL);
        if (c->client_sigalgs)
            REQUIRE(SSL_CTX_set1_client_sigalgs_list(s->ctx, c->client_sigalgs));
    }
    if (c->alpn)
        SSL_CTX_set_alpn_select_cb(s->ctx, select_http, NULL);
    if (c->no_ems)
        SSL_CTX_set_options(s->ctx, SSL_OP_NO_EXTENDED_MASTER_SECRET);
    if (c->cookie) {
        SSL_CTX_set_stateless_cookie_generate_cb(s->ctx, make_cookie);
        SSL_CTX_set_stateless_cookie_verify_cb(s->ctx, check_cookie);
        s->stateless = true;
    }
    REQUIRE(SSL_CTX_set_num_tickets(s->ctx, 2));
    s->ssl = SSL_new(s->ctx);
    s->in = BIO_new(BIO_s_mem());
    s->out = BIO_new(BIO_s_mem());
    REQUIRE(s->ssl && s->in && s->out);
    SSL_set_bio(s->ssl, s->in, s->out);
    SSL_set_accept_state(s->ssl);
}

static void server_close(server_t *s)
{
    SSL_free(s->ssl);
    SSL_CTX_free(s->ctx);
    memset(s, 0, sizeof *s);
}

static size_t server_take(server_t *s, uint8_t *out, size_t room)
{
    size_t size = 0;
    for (int n; size < room && (n = BIO_read(s->out, out + size, (int)(room - size))) > 0;)
        size += (size_t)n;
    REQUIRE(!BIO_ctrl_pending(s->out));
    return size;
}

/* One handshake step of the server. False when it gave up. */
static bool server_step(server_t *s)
{
    if (SSL_is_init_finished(s->ssl))
        return true;
    if (s->stateless) {
        int r = SSL_stateless(s->ssl);
        if (r < 0)
            return false;
        if (r == 0)
            return true;
        s->stateless = false;
    }
    int r = SSL_do_handshake(s->ssl);
    return r == 1 || SSL_get_error(s->ssl, r) == SSL_ERROR_WANT_READ;
}

/* The client under test. Its output goes to outbound when that is set. */
static tls_client_t client, spare;
static BIO *outbound;
/* Budgets that went into the path and into the server's own signature. */
static unsigned chain_work, verify_work;

static bool pump(tls_client_t *t)
{
    uint8_t out[TLS_SEND];
    for (unsigned i = 0; i < 1000000; ++i) {
        chain_work += t->job == J_CHAIN;
        verify_work += t->job == J_VERIFY;
        int n = tls_poll(t, out);
        if (n < 0)
            return false;
        REQUIRE(n <= TLS_SEND);
        if (n && outbound)
            REQUIRE(BIO_write(outbound, out, n) == n);
        if (!n && !busy(t))
            return true;
    }
    return false;
}

/* Bytes in pieces of at most chunk. False once the client gives up. */
static bool feed(tls_client_t *t, const uint8_t *p, size_t n, size_t chunk)
{
    for (size_t at = 0; at < n;) {
        if (!pump(t))
            return false;
        size_t m = n - at < chunk ? n - at : chunk;
        int used = tls_read(t, p + at, m, collect, &sink);
        if (used < 0)
            return false;
        at += (size_t)used;
    }
    return pump(t);
}

/* Server flights as they were sent and the client just before each. */
enum { FLIGHTS = 6 };
static uint8_t flights[FLIGHTS][1 << 15];
static size_t flight_size[FLIGHTS], flight_count;
static tls_client_t before[FLIGHTS];

static bool converse(server_t *s, tls_client_t *t, size_t chunk)
{
    static uint8_t buffer[1 << 16];
    outbound = s->in;
    flight_count = 0;
    for (unsigned turn = 0; turn < 32; ++turn) {
        if (!pump(t) || !server_step(s))
            return false;
        size_t size = server_take(s, buffer, sizeof buffer);
        if (!size)
            return t->phase == TLS_ACTIVE && SSL_is_init_finished(s->ssl) && !BIO_ctrl_pending(s->in);
        if (flight_count < FLIGHTS) {
            REQUIRE(size <= sizeof flights[0]);
            before[flight_count] = *t;
            memcpy(flights[flight_count], buffer, size);
            flight_size[flight_count++] = size;
        }
        if (!feed(t, buffer, size, chunk))
            return false;
    }
    return false;
}

static tls_peer_t trusting(void)
{
    return (tls_peer_t){.name = HOST, .now = now, .ca = root.der, .ca_size = root.size};
}

static void begin(tls_client_t *t, const tls_peer_t *peer)
{
    uint8_t random[64];
    REQUIRE(RAND_bytes(random, sizeof random) == 1);
    REQUIRE(tls_begin(t, peer, random));
}

/* A short exchange both ways and close_notify from each side. */
static bool exchange(server_t *s, tls_client_t *t)
{
    static uint8_t text[3000], back[3000];
    REQUIRE(RAND_bytes(text, sizeof text) == 1);
    sink.size = 0;
    if (SSL_write(s->ssl, text, sizeof text) != (int)sizeof text)
        return false;
    uint8_t buffer[1 << 15], out[TLS_SEND];
    size_t size = server_take(s, buffer, sizeof buffer);
    if (!feed(t, buffer, size, WHOLE) || sink.size != sizeof text || memcmp(sink.data, text, sizeof text))
        return false;
    int expect = TLS_DATA + (t->version == 13 ? 22 : t->cipher == TLS_CHACHA ? 21 : 29);
    int n = tls_write(t, text, TLS_DATA, out);
    if (n != expect || BIO_write(s->in, out, n) != n)
        return false;
    if (SSL_read(s->ssl, back, sizeof back) != TLS_DATA || memcmp(back, text, TLS_DATA))
        return false;
    if (SSL_shutdown(s->ssl) != 0)
        return false;
    size = server_take(s, buffer, sizeof buffer);
    if (!feed(t, buffer, size, WHOLE) || t->phase != TLS_DONE)
        return false;
    n = tls_close(t, out);
    if (n <= 0 || BIO_write(s->in, out, n) != n || SSL_read(s->ssl, back, 1) != 0 ||
        SSL_get_error(s->ssl, 0) != SSL_ERROR_ZERO_RETURN)
        return false;
    return t->phase == TLS_CLOSED;
}

/* A whole connection; false at the first step that fails. */
static bool connection(const config_t *c, const tls_peer_t *peer, size_t chunk)
{
    server_t s;
    server_open(&s, c);
    begin(&client, peer);
    bool ok = converse(&s, &client, chunk) && exchange(&s, &client);
    server_close(&s);
    handshakes += ok;
    return ok;
}

static const char *const suites13[] = {"TLS_CHACHA20_POLY1305_SHA256", "TLS_AES_128_GCM_SHA256",
                                       "TLS_AES_256_GCM_SHA384"};
static const char *const groups[] = {"X25519", "P-256", "P-384"};

/* TLS 1.3: every suite with every group and server signature scheme.
 * P-256 goes through a HelloRetryRequest. */
static void matrix13(void)
{
    static const struct {
        unsigned cert;
        const char *sigalgs;
    } keys[] = {
        {RSA2048, "rsa_pss_rsae_sha256"}, {RSA3072, "rsa_pss_rsae_sha384"}, {RSA4096, "rsa_pss_rsae_sha512"},
        {EC256, "ecdsa_secp256r1_sha256"}, {EC384, "ecdsa_secp384r1_sha384"},
    };
    tls_peer_t peer = trusting();
    for (unsigned s = 0; s < 3; ++s)
        for (unsigned g = 0; g < 3; ++g)
            for (unsigned k = 0; k < sizeof keys / sizeof *keys; ++k) {
                config_t c = {.version = TLS1_3_VERSION, .ciphers = suites13[s], .groups = groups[g],
                              .sigalgs = keys[k].sigalgs, .cert = &servers[keys[k].cert],
                              .extra = keys[k].cert == EC256 ? &mid : NULL};
                if (!connection(&c, &peer, WHOLE)) {
                    printf("TLS 1.3 %s %s %s failed\n", suites13[s], groups[g], keys[k].sigalgs);
                    ++test_failures;
                }
            }
}

/* TLS 1.2: ECDHE with each AEAD, both groups, every scheme. */
static void matrix12(void)
{
    static const char *const rsa[] = {"ECDHE-RSA-CHACHA20-POLY1305", "ECDHE-RSA-AES128-GCM-SHA256",
                                      "ECDHE-RSA-AES256-GCM-SHA384"};
    static const char *const ecdsa[] = {"ECDHE-ECDSA-CHACHA20-POLY1305", "ECDHE-ECDSA-AES128-GCM-SHA256",
                                        "ECDHE-ECDSA-AES256-GCM-SHA384"};
    static const struct {
        unsigned cert;
        const char *sigalgs;
    } keys[] = {
        {RSA2048, "RSA+SHA256"}, {RSA3072, "RSA+SHA384"}, {RSA4096, "RSA+SHA512"},
        {RSA2048, "rsa_pss_rsae_sha256"}, {RSA2048, "rsa_pss_rsae_sha384"}, {RSA4096, "rsa_pss_rsae_sha512"},
        {EC256, "ECDSA+SHA256"}, {EC256, "ECDSA+SHA384"}, {EC384, "ECDSA+SHA384"},
    };
    tls_peer_t peer = trusting();
    for (unsigned s = 0; s < 3; ++s)
        for (unsigned g = 0; g < 3; ++g)
            for (unsigned k = 0; k < sizeof keys / sizeof *keys; ++k) {
                bool ec = keys[k].cert >= EC256;
                config_t c = {.version = TLS1_2_VERSION, .ciphers = ec ? ecdsa[s] : rsa[s], .groups = groups[g],
                              .sigalgs = keys[k].sigalgs, .cert = &servers[keys[k].cert],
                              .extra = keys[k].cert == EC256 ? &mid : NULL};
                if (!connection(&c, &peer, WHOLE)) {
                    printf("TLS 1.2 %s %s %s failed\n", c.ciphers, groups[g], keys[k].sigalgs);
                    ++test_failures;
                }
            }
}

static size_t private_der(const chain_cert_t *c, uint8_t *out)
{
    unsigned char *p = out;
    int n = i2d_PrivateKey(c->key, &p); /* PKCS#1 or SEC1 */
    REQUIRE(n > 0 && n <= 4096);
    return (size_t)n;
}

/* Mutual TLS with each client key, PEM and DER, in both versions. */
static void client_certificates(void)
{
    static uint8_t key_der[4][4096], other[4096], pem[8192];
    size_t key_size[4];
    for (unsigned i = 0; i < 4; ++i)
        key_size[i] = private_der(&clients[i], key_der[i]);
    for (int version = TLS1_2_VERSION; version <= TLS1_3_VERSION; ++version) {
        bool v13 = version == TLS1_3_VERSION;
        for (unsigned i = 0; i < 4; ++i) {
            /* A TLS 1.2 server takes EC client keys only on its own groups. */
            config_t c = {.version = version, .ciphers = v13 ? suites13[1] : "ECDHE-RSA-AES128-GCM-SHA256",
                          .groups = "X25519:P-256", .cert = &servers[RSA2048], .client_ca = &client_ca};
            tls_peer_t peer = trusting();
            peer.cert = clients[i].der;
            peer.cert_size = clients[i].size;
            peer.key = key_der[i];
            peer.key_size = key_size[i];
            if (!connection(&c, &peer, WHOLE)) {
                printf("mutual TLS %x with client key %u failed\n", (unsigned)version, i);
                ++test_failures;
            }
        }
        /* The EC key as PKCS#8 from PEM, over a P-256 key exchange. */
        BIO *b = BIO_new(BIO_s_mem());
        REQUIRE(b && PEM_write_bio_PrivateKey(b, clients[3].key, NULL, NULL, 0, NULL, NULL));
        int n = BIO_read(b, pem, sizeof pem);
        BIO_free(b);
        int der = tls_pem(pem, (size_t)n, NULL);
        CHECK(der > 0);
        config_t c = {.version = version, .ciphers = v13 ? suites13[0] : "ECDHE-RSA-AES128-GCM-SHA256",
                      .groups = "P-256", .cert = &servers[RSA2048], .client_ca = &client_ca};
        tls_peer_t peer = trusting();
        peer.cert = clients[3].der;
        peer.cert_size = clients[3].size;
        peer.key = pem;
        peer.key_size = (size_t)der;
        CHECK(connection(&c, &peer, WHOLE));

        /* Schemes the server limits the client to. PKCS#1 v1.5 only in TLS 1.2. */
        static const char *const limits[] = {"RSA+SHA256", "RSA+SHA384", "rsa_pss_rsae_sha384"};
        for (unsigned l = v13 ? 2 : 0; l < 3; ++l) {
            c.client_sigalgs = limits[l];
            peer.cert = clients[0].der;
            peer.cert_size = clients[0].size;
            peer.key = key_der[0];
            peer.key_size = key_size[0];
            CHECK(connection(&c, &peer, WHOLE));
        }
        c.client_sigalgs = "ECDSA+SHA384";
        peer.cert = clients[3].der;
        peer.cert_size = clients[3].size;
        peer.key = key_der[3];
        peer.key_size = key_size[3];
        CHECK_EQ(connection(&c, &peer, WHOLE), !v13);

        /* Without a certificate the client answers with an empty one. */
        c.client_sigalgs = NULL;
        peer = trusting();
        CHECK(!connection(&c, &peer, WHOLE));
        c.optional = true;
        CHECK(connection(&c, &peer, WHOLE));
        /* A certificate the server does not trust. */
        c.optional = false;
        peer.cert = stranger.der;
        peer.cert_size = stranger.size;
        peer.key = other;
        peer.key_size = private_der(&stranger, other);
        CHECK(!connection(&c, &peer, WHOLE));
    }
}

static void options(void)
{
    /* ALPN, and the extended master secret with and without. */
    for (int version = TLS1_2_VERSION; version <= TLS1_3_VERSION; ++version) {
        config_t c = {.version = version,
                      .ciphers = version == TLS1_3_VERSION ? suites13[2] : "ECDHE-ECDSA-AES256-GCM-SHA384",
                      .groups = "X25519", .cert = &servers[EC384], .alpn = true};
        tls_peer_t peer = trusting();
        peer.alpn = true;
        server_t s;
        server_open(&s, &c);
        begin(&client, &peer);
        CHECK(converse(&s, &client, WHOLE) && client.alpn);
        CHECK_EQ(client.ems, version == TLS1_2_VERSION);
        server_close(&s);
        peer.alpn = false;
        c.alpn = false;
        c.no_ems = true;
        server_open(&s, &c);
        begin(&client, &peer);
        CHECK(converse(&s, &client, WHOLE) && !client.alpn && !client.ems);
        CHECK(exchange(&s, &client));
        server_close(&s);
    }
    /* Byte by byte, and stateless retries with a cookie. */
    config_t c = {.version = TLS1_3_VERSION, .ciphers = suites13[0], .groups = "X25519",
                  .cert = &servers[RSA2048]};
    tls_peer_t peer = trusting();
    CHECK(connection(&c, &peer, 1));
    c.cookie = true;
    CHECK(connection(&c, &peer, WHOLE));
    c.groups = "P-256";
    CHECK(connection(&c, &peer, 3));
    c = (config_t){.version = TLS1_2_VERSION, .ciphers = "ECDHE-RSA-CHACHA20-POLY1305", .groups = "P-256",
                   .cert = &servers[RSA2048]};
    CHECK(connection(&c, &peer, 1));

    /* Trust through a pin of the intermediate the server sends, or of the leaf. */
    static uint8_t pins[2][32];
    tls_hash(32, mid.der, mid.size, pins[0]);
    tls_hash(32, servers[EC256].der, servers[EC256].size, pins[1]);
    c = (config_t){.version = TLS1_3_VERSION, .ciphers = suites13[0], .groups = "X25519",
                   .cert = &servers[EC256], .extra = &mid};
    peer = (tls_peer_t){.name = HOST, .now = now, .pins = (const uint8_t (*)[32])pins, .pin_count = 1};
    CHECK(connection(&c, &peer, WHOLE));
    peer.pins = (const uint8_t (*)[32])pins[1];
    CHECK(connection(&c, &peer, WHOLE));
    c.cert = &servers[RSA2048];
    c.extra = NULL;
    CHECK(!connection(&c, &peer, WHOLE));
    /* Another name, an IP literal, and roots that do not know the test root. */
    peer = trusting();
    peer.name = "other.example.test";
    CHECK(!connection(&c, &peer, WHOLE));
    peer.name = "192.0.2.1";
    CHECK(!connection(&c, &peer, WHOLE));
    peer = (tls_peer_t){.name = HOST, .now = now, .roots = true};
    CHECK(!connection(&c, &peer, WHOLE));
}

/* Handshake messages inside records. The test holds the keys through a
 * copy of the client, so it can write as the server. */
static size_t split(const uint8_t *p, size_t n, size_t at[10])
{
    size_t count = 0;
    for (size_t i = 0; i < n && count < 9; i += 4 + length(p + i + 1))
        at[count++] = i;
    at[count] = n;
    return count;
}

static size_t open_records(const tls_client_t *keys, const uint8_t *p, size_t n, uint8_t *plain)
{
    static tls_client_t reader;
    reader = *keys;
    size_t out = 0;
    for (size_t at = 0; at < n;) {
        REQUIRE(n - at >= 5);
        unsigned size = word(p + at + 3), type = p[at];
        REQUIRE(size <= n - at - 5);
        at += 5;
        if (type == CCS) {
            at += size;
            continue;
        }
        memcpy(reader.header, p + at - 5, 5);
        memcpy(reader.wire, p + at, size);
        reader.total = 0;
        at += size;
        REQUIRE(unseal(&reader, &type, &size) && type == HANDSHAKE);
        memcpy(plain + out, reader.wire, size);
        out += size;
    }
    return out;
}

/* Writes as the server, with the keys the client reads with. */
static tls_client_t writer;
static void write_as_server(const tls_client_t *keys)
{
    writer = *keys;
    writer.write = keys->read;
}

static size_t seal_more(const uint8_t *plain, size_t n, size_t piece, unsigned type, uint8_t *wire)
{
    size_t out = 0, at = 0;
    if (piece > TLS_DATA)
        piece = TLS_DATA;
    do {
        size_t m = n - at < piece ? n - at : piece;
        int size = seal(&writer, type, plain + at, m, wire + out);
        REQUIRE(size > 0);
        out += (size_t)size;
        at += m;
    } while (at < n);
    return out;
}

static size_t seal_records(const tls_client_t *keys, const uint8_t *plain, size_t n, size_t piece,
                           unsigned type, uint8_t *wire)
{
    write_as_server(keys);
    return seal_more(plain, n, piece, type, wire);
}

/* One TLS 1.2 record of any size, sealed as the server would. */
static size_t seal12(const tls_client_t *keys, const uint8_t *p, size_t n, unsigned type, uint8_t *out)
{
    write_as_server(keys);
    size_t size = tls_record_seal(12, writer.cipher, &writer.write, type, p, n, out);
    REQUIRE(size);
    return size;
}

static size_t plain_records(const uint8_t *plain, size_t n, size_t piece, uint8_t *wire)
{
    size_t out = 0, at = 0;
    do {
        size_t m = n - at < piece ? n - at : piece;
        wire[out] = HANDSHAKE;
        put(wire + out + 1, 0x303);
        put(wire + out + 3, (unsigned)m);
        memcpy(wire + out + 5, plain + at, m);
        out += 5 + m;
        at += m;
    } while (at < n);
    return out;
}

static uint8_t plain[1 << 15], changed[1 << 15], wire[1 << 17], copy[1 << 17];

/* One sealed TLS 1.3 record with zero padding after the inner type. */
static size_t seal_padded(const tls_client_t *keys, const uint8_t *p, size_t n, size_t padding, uint8_t *out)
{
    write_as_server(keys);
    uint8_t iv[12];
    memcpy(iv, writer.write.iv, 12);
    for (unsigned i = 0; i < 8; ++i)
        iv[11 - i] ^= (uint8_t)(writer.write.sequence >> (8 * i));
    size_t inner = n + 1 + padding;
    out[0] = APP;
    put(out + 1, 0x303);
    put(out + 3, (unsigned)inner + 16);
    memcpy(out + 5, p, n);
    out[5 + n] = HANDSHAKE;
    memset(out + 6 + n, 0, padding);
    tls_seal(writer.cipher, writer.write.key, iv, out, 5, out + 5, inner, out + 5 + inner);
    return 5 + inner + 16;
}
static tls_client_t keyed; /* TLS 1.3 client just after the ServerHello */

/* Feeds the sealed flight to a copy of the keyed client. */
static bool sealed(const uint8_t *p, size_t n, size_t piece)
{
    client = keyed;
    outbound = NULL;
    size_t size = seal_records(&keyed, p, n, piece, HANDSHAKE, wire);
    return feed(&client, wire, size, WHOLE) && client.state == S_APP && !client.job;
}

/* A flight the test writes as the server would: its own EncryptedExtensions,
 * certificates and signature, and a Finished that matches. */
typedef struct {
    const uint8_t *extensions;
    size_t extensions_size;
    const chain_cert_t *certs[3];
    size_t count;
    uint8_t context;
    bool entry_extension;
    EVP_PKEY *signer;
    int salt;
    unsigned scheme;
} forgery_t;

static size_t append(uint8_t *out, unsigned type, const uint8_t *body, size_t size)
{
    out[0] = (uint8_t)type;
    put3(out + 1, (unsigned)size);
    memcpy(out + 4, body, size);
    return 4 + size;
}

static bool forged(const forgery_t *f)
{
    static uint8_t body[1 << 14];
    static tls_client_t t;
    t = keyed;
    size_t n = 0, size;
    put(body, (unsigned)f->extensions_size);
    if (f->extensions_size)
        memcpy(body + 2, f->extensions, f->extensions_size);
    n += append(changed + n, EXTENSIONS, body, 2 + f->extensions_size);
    body[0] = f->context;
    size = 4;
    for (size_t i = 0; i < f->count; ++i) {
        const chain_cert_t *c = f->certs[i];
        put3(body + size, (unsigned)c->size);
        memcpy(body + size + 3, c->der, c->size);
        size += 3 + c->size;
        if (f->entry_extension && !i && f->count > 1) {
            /* The next entry, whole, as the leaf's extensions: a client that
               skipped only the length would read a valid chain. */
            const chain_cert_t *next = f->certs[++i];
            put(body + size, (unsigned)(3 + next->size + 2));
            put3(body + size + 2, (unsigned)next->size);
            memcpy(body + size + 5, next->der, next->size);
            put(body + size + 5 + next->size, 0);
            size += 2 + 3 + next->size + 2;
            continue;
        }
        put(body + size, 0);
        size += 2;
    }
    put3(body + 1, (unsigned)size - 4);
    n += append(changed + n, CERTIFICATE, body, size);
    add(&t, changed, n);

    static const char context[] = "TLS 1.3, server CertificateVerify";
    uint8_t content[64 + sizeof context + 48];
    memset(content, 32, 64);
    memcpy(content + 64, context, sizeof context);
    transcript(&t, t.hash, content + 64 + sizeof context);
    tls_scheme_t s;
    REQUIRE(tls_scheme(f->scheme, false, &s));
    const EVP_MD *md = s.hash == 64 ? EVP_sha512() : s.hash == 48 ? EVP_sha384() : EVP_sha256();
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_PKEY_CTX *pctx = NULL;
    size = sizeof body - 4;
    REQUIRE(ctx && EVP_DigestSignInit(ctx, &pctx, md, NULL, f->signer) == 1);
    if ((f->scheme >> 8) == 8) {
        REQUIRE(EVP_PKEY_CTX_set_rsa_padding(pctx, RSA_PKCS1_PSS_PADDING) == 1);
        REQUIRE(EVP_PKEY_CTX_set_rsa_pss_saltlen(pctx, f->salt) == 1);
    }
    REQUIRE(EVP_DigestSign(ctx, body + 4, &size, content, 64 + sizeof context + t.hash) == 1);
    EVP_MD_CTX_free(ctx);
    put(body, f->scheme);
    put(body + 2, (unsigned)size);
    size_t at = n;
    n += append(changed + n, VERIFY, body, 4 + size);
    add(&t, changed + at, n - at);
    finished13(&t, t.server, body);
    n += append(changed + n, FINISHED, body, t.hash);
    return sealed(changed, n, 16384);
}

/* TLS 1.3 flights cut, changed and reordered, for one configuration. */
static void robust13(void)
{
    config_t c = {.version = TLS1_3_VERSION, .ciphers = suites13[1], .groups = "X25519",
                  .cert = &servers[RSA2048], .extra = &root};
    tls_peer_t peer = trusting();
    server_t s;
    server_open(&s, &c);
    begin(&client, &peer);
    REQUIRE(converse(&s, &client, WHOLE));
    server_close(&s);
    outbound = NULL;
    const uint8_t *flight = flights[0];
    size_t size = flight_size[0], hello = 5 + word(flight + 3);
    static tls_client_t start;
    start = before[0];
    client = start;
    outbound = NULL;
    REQUIRE(feed(&client, flight, hello, WHOLE) && client.reading);
    keyed = client;
    size_t n = open_records(&keyed, flight + hello, size - hello, plain), at[10];
    size_t count = split(plain, n, at);
    CHECK_EQ(count, 4);

    /* Sealed again in records of any size, it still passes. */
    static const size_t pieces[] = {1, 2, 3, 4, 5, 100, 1000, 4096};
    for (size_t i = 0; i < sizeof pieces / sizeof *pieces; ++i)
        CHECK(sealed(plain, n, pieces[i]));
    client = start;
    CHECK(feed(&client, flight, size, 1) && client.state == S_APP);

    /* Each message cut short with its length written to match, with
     * lengths that say more or less, left out, sent twice, preceded by
     * a stranger, or swapped with the next. */
    for (size_t i = 0; i < count; ++i) {
        size_t body = at[i + 1] - at[i] - 4;
        for (size_t cut = 0; cut < body; cut += 1 + cut / 8) {
            memcpy(changed, plain, at[i] + 4 + cut);
            put3(changed + at[i] + 1, (unsigned)cut);
            memcpy(changed + at[i] + 4 + cut, plain + at[i + 1], n - at[i + 1]);
            CHECK(!sealed(changed, n - body + cut, 16384));
        }
        static const long deltas[] = {-4, -1, 1, 255, 4096, 16384, 1 << 20};
        for (size_t d = 0; d < sizeof deltas / sizeof *deltas; ++d) {
            long len = (long)body + deltas[d];
            if (len < 0)
                continue;
            memcpy(changed, plain, n);
            put3(changed + at[i] + 1, (unsigned)len);
            CHECK(!sealed(changed, n, 16384));
        }
        memcpy(changed, plain, at[i]);
        memcpy(changed + at[i], plain + at[i + 1], n - at[i + 1]);
        CHECK(!sealed(changed, n - (at[i + 1] - at[i]), 16384));
        memcpy(changed, plain, at[i + 1]);
        memcpy(changed + at[i + 1], plain + at[i], n - at[i]);
        CHECK(!sealed(changed, n + at[i + 1] - at[i], 16384));
        static const uint8_t strangers[][4] = {{99, 0, 0, 0}, {13, 0, 0, 0}, {4, 0, 0, 0}, {24, 0, 0, 0}};
        for (size_t k = 0; k < 4; ++k) {
            memcpy(changed, plain, at[i]);
            memcpy(changed + at[i], strangers[k], 4);
            memcpy(changed + at[i] + 4, plain + at[i], n - at[i]);
            CHECK(!sealed(changed, n + 4, 16384));
        }
        if (i + 1 < count) {
            size_t a = at[i + 1] - at[i], b = at[i + 2] - at[i + 1];
            memcpy(changed, plain, n);
            memcpy(changed + at[i], plain + at[i + 1], b);
            memcpy(changed + at[i] + b, plain + at[i], a);
            CHECK(!sealed(changed, n, 16384));
        }
    }
    /* Nothing may follow Finished under the handshake keys. */
    for (size_t extra = 1; extra <= 5; ++extra) {
        memcpy(changed, plain, n);
        memcpy(changed + n, "\4\0\0\1\0", extra);
        CHECK(!sealed(changed, n + extra, 16384));
    }
    /* Changed bits, in the sealed messages and anywhere on the wire. */
    for (size_t i = 0; i < n; i += 1 + i / 400) {
        memcpy(changed, plain, n);
        changed[i] ^= (uint8_t)(1u << (i % 8));
        CHECK(!sealed(changed, n, 16384));
    }
    for (size_t i = 0; i < size; i += 1 + i / 300) {
        memcpy(copy, flight, size);
        copy[i] ^= (uint8_t)(1u << (i % 8));
        client = start;
        CHECK(!feed(&client, copy, size, WHOLE) || client.state != S_APP);
    }
    /* Cut anywhere, the client waits and never finishes. */
    for (size_t cut = 0; cut < size; cut += 1 + cut / 50) {
        client = start;
        CHECK(feed(&client, flight, cut, WHOLE) && client.state != S_APP);
    }
    /* Padding counts towards the 2^14 + 1 bytes of a record, section 5.4. */
    client = keyed;
    CHECK(feed(&client, wire, seal_padded(&keyed, plain, n, 300, wire), WHOLE) && client.state == S_APP);
    client = keyed;
    CHECK(feed(&client, wire, seal_padded(&keyed, plain, at[1], 16384 - at[1], wire), WHOLE) &&
          client.state == S_REQUEST);
    client = keyed;
    CHECK(!feed(&client, wire, seal_padded(&keyed, plain, at[1], 16385 - at[1], wire), WHOLE));
    client = keyed;
    CHECK(!feed(&client, wire, seal_padded(&keyed, plain, 0, 40, wire), WHOLE));
    /* Record layer: a wrong inner type, version or size. */
    static const uint8_t others[] = {APP, ALERT, CCS, 24};
    for (size_t i = 0; i < sizeof others; ++i) {
        client = keyed;
        size_t m = seal_records(&keyed, plain, n, 16384, others[i], wire);
        CHECK(!feed(&client, wire, m, WHOLE));
    }
    memcpy(copy, flight, size);
    put(copy + 1, 0x301);
    client = start;
    CHECK(!feed(&client, copy, size, WHOLE));
    memcpy(copy, flight, size);
    put(copy + 3, 0);
    client = start;
    CHECK(!feed(&client, copy, size, WHOLE) && client.phase == TLS_FAILED);
    memcpy(copy, flight, hello);
    memset(copy + hello, 0, 16385);
    put(copy + 3, 16385);
    client = start;
    CHECK(!feed(&client, copy, 5 + 16385, WHOLE));
    memcpy(copy, flight + hello, size - hello);
    put(copy + 3, TLS_WIRE + 1);
    client = keyed;
    CHECK(!feed(&client, copy, size - hello, WHOLE));
    /* Compatibility ChangeCipherSpec records are dropped, odd ones refused. */
    static const uint8_t change[6] = {CCS, 3, 3, 0, 1, 1};
    memcpy(copy, change, 6);
    memcpy(copy + 6, flight, size);
    client = start;
    CHECK(feed(&client, copy, size + 6, WHOLE) && client.state == S_APP);
    copy[5] = 2;
    client = start;
    CHECK(!feed(&client, copy, size + 6, WHOLE));
    /* Handshake bytes in the clear after the ServerHello. */
    memcpy(copy, flight, hello);
    memcpy(copy + hello, "\x08\0\0\2\0", 5);
    put(copy + 3, word(flight + 3) + 5);
    client = start;
    CHECK(!feed(&client, copy, hello + 5, WHOLE));
    /* The ServerHello over two records. */
    memcpy(copy, flight, 25);
    put(copy + 3, 20);
    memcpy(copy + 25, flight, 5);
    put(copy + 28, (unsigned)(hello - 25));
    memcpy(copy + 30, flight + 25, size - 25);
    client = start;
    CHECK(feed(&client, copy, size + 5, WHOLE) && client.state == S_APP);
    /* A plaintext alert during the handshake. */
    static const uint8_t alert[7] = {ALERT, 3, 3, 0, 2, 2, 40};
    client = start;
    CHECK(!feed(&client, alert, sizeof alert, WHOLE) && client.phase == TLS_FAILED);

    /* Forged flights. Section 4.3.1: only offered extensions; 4.4.2: no
     * extensions in entries and an empty context; 4.4.3: the leaf signs
     * with a scheme that suits its key. */
    static const uint8_t named[] = {0, 0, 0, 0}, informed[] = {0, 10, 0, 4, 0, 2, 0, 29};
    static const uint8_t alpn[] = {0, 16, 0, 11, 0, 9, 8, 'h', 't', 't', 'p', '/', '1', '.', '1'};
    static const uint8_t unoffered[] = {0, 35, 0, 0}, twice[] = {0, 0, 0, 0, 0, 0, 0, 0};
    forgery_t good = {.certs = {&servers[RSA2048], &root}, .count = 2, .signer = servers[RSA2048].key,
                      .salt = 32, .scheme = 0x804};
    forgery_t f = good;
    CHECK(forged(&f));
    f.extensions = named;
    f.extensions_size = sizeof named;
    CHECK(forged(&f));
    f.extensions = informed;
    f.extensions_size = sizeof informed;
    CHECK(forged(&f));
    f.extensions = alpn;
    f.extensions_size = sizeof alpn;
    CHECK(!forged(&f));
    keyed.peer.alpn = true;
    CHECK(forged(&f) && client.alpn);
    keyed.peer.alpn = false;
    f.extensions = unoffered;
    f.extensions_size = sizeof unoffered;
    CHECK(!forged(&f));
    f.extensions = twice;
    f.extensions_size = sizeof twice;
    CHECK(!forged(&f));
    f = good;
    f.certs[2] = &stranger;
    f.count = 3;
    CHECK(forged(&f));
    f.count = 1;
    CHECK(forged(&f)); /* the extra CA is the issuer */
    f.count = 0;
    CHECK(!forged(&f));
    f = good;
    f.certs[0] = &root;
    f.certs[1] = &servers[RSA2048];
    CHECK(!forged(&f));
    f = good;
    f.context = 1;
    CHECK(!forged(&f));
    f = good;
    f.entry_extension = true;
    CHECK(!forged(&f));
    f = good;
    f.signer = servers[RSA3072].key;
    CHECK(!forged(&f));
    f = good;
    f.salt = 20;
    CHECK(!forged(&f));
    f.salt = 48;
    f.scheme = 0x805;
    CHECK(forged(&f));
    f = good;
    f.scheme = 0x401;
    CHECK(!forged(&f));
    f = good;
    f.certs[0] = &servers[EC256];
    f.certs[1] = &mid;
    f.signer = servers[EC256].key;
    f.scheme = 0x403;
    CHECK(forged(&f));
    f.scheme = 0x503; /* SHA-384 with a P-256 key: the wrong curve for TLS 1.3 */
    CHECK(!forged(&f));
    f.certs[0] = &stranger;
    f.signer = stranger.key;
    f.scheme = 0x804;
    CHECK(!forged(&f));
}

/* TLS 1.3 KeyUpdate in both forms, and what may not come with it. */
static void key_updates(void)
{
    config_t c = {.version = TLS1_3_VERSION, .ciphers = suites13[2], .groups = "X25519", .cert = &servers[EC256],
                  .extra = &mid};
    tls_peer_t peer = trusting();
    server_t s;
    server_open(&s, &c);
    begin(&client, &peer);
    REQUIRE(converse(&s, &client, WHOLE));
    static uint8_t buffer[1 << 15];
    uint8_t out[TLS_SEND], back[64];
    for (int round = 0; round < 3; ++round) {
        CHECK(SSL_key_update(s.ssl, round ? SSL_KEY_UPDATE_REQUESTED : SSL_KEY_UPDATE_NOT_REQUESTED));
        CHECK_EQ(SSL_write(s.ssl, "update", 6), 6);
        sink.size = 0;
        size_t size = server_take(&s, buffer, sizeof buffer);
        CHECK(feed(&client, buffer, size, WHOLE) && sink.size == 6);
        int n = tls_write(&client, (const uint8_t *)"reply", 5, out);
        CHECK(n > 0 && BIO_write(s.in, out, n) == n);
        CHECK_EQ(SSL_read(s.ssl, back, sizeof back), 5);
    }
    /* Forged with the server's keys: KeyUpdate says 0 or 1 and ends its record. */
    static tls_client_t active;
    active = client;
    static const uint8_t bad[][9] = {{24, 0, 0, 1, 2}, {24, 0, 0, 2, 0, 0}, {24, 0, 0, 1, 0, 4, 0, 0, 0}};
    static const size_t bad_size[] = {5, 6, 9};
    for (unsigned i = 0; i < 3; ++i) {
        client = active;
        size_t size = seal_records(&active, bad[i], bad_size[i], 16384, HANDSHAKE, wire);
        CHECK(!feed(&client, wire, size, WHOLE));
    }
    /* Split over two records it is fine: it still ends the second. */
    client = active;
    write_as_server(&active);
    size_t size = seal_more(bad[0], 4, 16384, HANDSHAKE, wire);
    size += seal_more((const uint8_t *)"\0", 1, 16384, HANDSHAKE, wire + size);
    CHECK(feed(&client, wire, size, WHOLE) && client.phase == TLS_ACTIVE);
    /* A replayed or reordered record breaks the connection. */
    CHECK_EQ(SSL_write(s.ssl, "one", 3), 3);
    CHECK_EQ(SSL_write(s.ssl, "two", 3), 3);
    size = server_take(&s, buffer, sizeof buffer);
    size_t first = 5 + word(buffer + 3);
    client = active;
    CHECK(feed(&client, buffer, first, WHOLE));
    CHECK(!feed(&client, buffer, first, WHOLE));
    client = active;
    CHECK(!feed(&client, buffer + first, size - first, WHOLE));
    client = active;
    sink.size = 0;
    CHECK(feed(&client, buffer, size, WHOLE) && sink.size == 6);
    server_close(&s);
}

/* TLS 1.3 retry requests: a group already offered, a second retry, a suite change. */
static void retries(void)
{
    config_t c = {.version = TLS1_3_VERSION, .ciphers = "TLS_AES_128_GCM_SHA256:TLS_CHACHA20_POLY1305_SHA256",
                  .groups = "P-256", .cert = &servers[RSA2048]};
    tls_peer_t peer = trusting();
    server_t s;
    server_open(&s, &c);
    begin(&client, &peer);
    REQUIRE(converse(&s, &client, WHOLE) && flight_count >= 2);
    server_close(&s);
    outbound = NULL;
    const uint8_t *retry = flights[0];
    size_t size = flight_size[0];
    memcpy(copy, retry, size);
    uint8_t *share = find(copy, size, "\0\x33\0\x02\0\x17", 6);
    REQUIRE(share);
    share[5] = 29;
    client = before[0];
    CHECK(!feed(&client, copy, size, WHOLE));
    client = before[0];
    CHECK(feed(&client, retry, size, WHOLE) && client.retried && !client.job);
    /* A second retry request, refused as it arrives. */
    CHECK(!feed(&client, retry, size, WHOLE) && client.phase == TLS_FAILED);
    /* Another suite than the retry named, refused at the ServerHello. */
    size_t hello = 5 + word(flights[1] + 3);
    memcpy(copy, flights[1], hello);
    REQUIRE(copy[5] == SERVER_HELLO && copy[43] == 0);
    put(copy + 44, word(copy + 44) == 0x1301 ? 0x1303 : 0x1301);
    client = before[1];
    CHECK(!feed(&client, copy, hello, WHOLE) && client.phase == TLS_FAILED);
    client = before[1];
    CHECK(feed(&client, flights[1], hello, WHOLE) && client.reading);
    client = before[1];
    CHECK(feed(&client, flights[1], flight_size[1], WHOLE) && client.state == S_APP);
}

/* TLS 1.2 flights changed, cut and forged. */
static tls_client_t hello12;
static uint8_t flight12_kept[1 << 15]; /* the server's answer to it */
static size_t flight12_size;

/* Feeds a first flight, then answers as the server with a Finished that
 * matches whatever the client saw. True when the client accepts it. */
static bool finish12(const uint8_t *first, size_t n)
{
    client = hello12;
    outbound = NULL;
    if (!feed(&client, first, n, WHOLE) || client.state != S12_CCS)
        return false;
    static tls_client_t t;
    t = client;
    uint8_t message[16] = {FINISHED, 0, 0, 12};
    finished12(&t, "server finished", message + 4);
    memcpy(wire, "\x14\x03\x03\x00\x01\x01", 6);
    size_t size = 6 + seal_records(&t, message, sizeof message, 16384, HANDSHAKE, wire + 6);
    return feed(&client, wire, size, WHOLE) && client.phase == TLS_ACTIVE;
}

static void robust12(void)
{
    config_t c = {.version = TLS1_2_VERSION, .ciphers = "ECDHE-RSA-AES256-GCM-SHA384", .groups = "X25519",
                  .cert = &servers[RSA2048], .client_ca = &client_ca, .optional = true};
    tls_peer_t peer = trusting();
    server_t s;
    server_open(&s, &c);
    begin(&client, &peer);
    REQUIRE(converse(&s, &client, WHOLE) && flight_count == 2);
    server_close(&s);
    outbound = NULL;
    hello12 = before[0];
    flight12_size = flight_size[0];
    memcpy(flight12_kept, flights[0], flight12_size);
    size_t n = 0, at[10];
    for (size_t i = 0; i < flight_size[0];) {
        size_t size = word(flights[0] + i + 3);
        REQUIRE(flights[0][i] == HANDSHAKE);
        memcpy(plain + n, flights[0] + i + 5, size);
        n += size;
        i += 5 + size;
    }
    size_t count = split(plain, n, at);
    CHECK_EQ(count, 5);
    static const uint8_t types[] = {SERVER_HELLO, CERTIFICATE, KEY_EXCHANGE, REQUEST, HELLO_DONE};
    for (size_t i = 0; i < count && i < 5; ++i)
        CHECK_EQ(plain[at[i]], types[i]);
    CHECK(finish12(flights[0], flight_size[0]));
    CHECK(finish12(wire, plain_records(plain, n, 7, wire)));

    /* The real second flight: byte by byte, cut, changed. */
    const uint8_t *second = flights[1];
    size_t second_size = flight_size[1];
    client = before[1];
    CHECK(feed(&client, second, second_size, 1) && client.phase == TLS_ACTIVE);
    for (size_t cut = 0; cut < second_size; ++cut) {
        client = before[1];
        CHECK(feed(&client, second, cut, WHOLE) && client.phase == TLS_HANDSHAKE);
    }
    for (size_t i = 0; i < second_size; ++i) {
        memcpy(copy, second, second_size);
        copy[i] ^= (uint8_t)(1u << (i % 8));
        client = before[1];
        CHECK(!feed(&client, copy, second_size, WHOLE) || client.phase != TLS_ACTIVE);
    }
    /* ChangeCipherSpec exactly once, right before an encrypted Finished. */
    memcpy(copy, second, 6);
    memcpy(copy + 6, second, second_size);
    client = before[1];
    CHECK(!feed(&client, copy, second_size + 6, WHOLE));
    client = before[1];
    CHECK(!feed(&client, second + 6, second_size - 6, WHOLE));
    uint8_t message[16] = {FINISHED, 0, 0, 12};
    client = before[1];
    finished12(&client, "server finished", message + 4);
    memcpy(copy, second, 6);
    plain_records(message, 16, 16384, copy + 6);
    CHECK(!feed(&client, copy, 6 + 21, WHOLE));

    /* The first flight: changed bits, cuts, each message out, twice or swapped. */
    for (size_t i = 0; i < n; i += 1 + i / 200) {
        memcpy(changed, plain, n);
        changed[i] ^= (uint8_t)(1u << (i % 8));
        client = hello12;
        size_t size = plain_records(changed, n, 16384, wire);
        bool through = feed(&client, wire, size, WHOLE) && client.state == S12_CCS &&
                       feed(&client, second, second_size, WHOLE);
        CHECK(!through || client.phase != TLS_ACTIVE);
    }
    for (size_t cut = 0; cut < flight_size[0]; cut += 1 + cut / 40) {
        client = hello12;
        CHECK(feed(&client, flights[0], cut, WHOLE) && client.state != S12_CCS);
    }
    for (size_t i = 0; i < count; ++i) {
        if (plain[at[i]] != REQUEST) { /* optional */
            memcpy(changed, plain, at[i]);
            memcpy(changed + at[i], plain + at[i + 1], n - at[i + 1]);
            CHECK(!finish12(wire, plain_records(changed, n - (at[i + 1] - at[i]), 16384, wire)));
        }
        memcpy(changed, plain, at[i + 1]);
        memcpy(changed + at[i + 1], plain + at[i], n - at[i]);
        CHECK(!finish12(wire, plain_records(changed, n + at[i + 1] - at[i], 16384, wire)));
        if (i + 1 < count) {
            size_t a = at[i + 1] - at[i], b = at[i + 2] - at[i + 1];
            memcpy(changed, plain, n);
            memcpy(changed + at[i], plain + at[i + 1], b);
            memcpy(changed + at[i] + b, plain + at[i], a);
            CHECK(!finish12(wire, plain_records(changed, n, 16384, wire)));
        }
    }
    /* Bytes after ServerHelloDone, and a ChangeCipherSpec too early. */
    memcpy(changed, plain, n);
    memcpy(changed + n, "\x0e\0", 2);
    CHECK(!finish12(wire, plain_records(changed, n + 2, 16384, wire)));
    size_t size = plain_records(plain, at[4], 16384, copy);
    memcpy(copy + size, "\x14\x03\x03\x00\x01\x01", 6);
    size += 6;
    size += plain_records(plain + at[4], n - at[4], 16384, copy + size);
    CHECK(!finish12(copy, size));

    /* The downgrade sentinel fails at the ServerHello itself. */
    size_t hello = at[1];
    memcpy(changed, plain, n);
    memcpy(changed + 4 + 2 + 24, "DOWNGRD\x01", 8);
    client = hello12;
    CHECK(!feed(&client, wire, plain_records(changed, hello, 16384, wire), WHOLE) && client.phase == TLS_FAILED);
    client = hello12;
    CHECK(feed(&client, wire, plain_records(plain, hello, 16384, wire), WHOLE) && client.state == S12_CERT);
    /* A TLS 1.3 suite without supported_versions. */
    unsigned sid = plain[4 + 34], suite = 4 + 35 + sid;
    memcpy(changed, plain, n);
    put(changed + suite, 0x1301);
    CHECK(!finish12(wire, plain_records(changed, n, 16384, wire)));
    /* An ECDSA suite with an RSA leaf, refused at the certificate. */
    put(changed + suite, 0xc02c);
    client = hello12;
    CHECK(!feed(&client, wire, plain_records(changed, at[2], 16384, wire), WHOLE) && client.phase == TLS_FAILED);
    /* Extensions: one not offered, renegotiation_info not empty. */
    size_t ext = suite + 3;
    REQUIRE(word(plain + ext) == hello - ext - 2);
    memcpy(changed, plain, hello);
    memcpy(changed + hello, "\0\x23\0\0", 4);
    memcpy(changed + hello + 4, plain + hello, n - hello);
    put3(changed + 1, (unsigned)hello);
    put(changed + ext, word(plain + ext) + 4);
    CHECK(!finish12(wire, plain_records(changed, n + 4, 16384, wire)));
    memcpy(changed, plain, n);
    uint8_t *reneg = find(changed + ext, hello - ext, "\xff\x01\0\x01\0", 5);
    REQUIRE(reneg);
    reneg[4] = 1;
    CHECK(!finish12(wire, plain_records(changed, n, 16384, wire)));
    memcpy(changed, plain, n);
    uint8_t *ems = find(changed + ext, hello - ext, "\0\x17\0\0", 4);
    REQUIRE(ems);
    ems[1] = 0x16; /* encrypt_then_mac, never offered */
    CHECK(!finish12(wire, plain_records(changed, n, 16384, wire)));

    /* After the handshake: HelloRequest is refused, close_notify ends it. */
    c.client_ca = NULL;
    server_open(&s, &c);
    begin(&client, &peer);
    REQUIRE(converse(&s, &client, WHOLE));
    server_close(&s);
    outbound = NULL;
    static tls_client_t active;
    active = client;
    /* Application data: 2^14 bytes in one record, never more. */
    memset(plain, 'x', 16385);
    sink.size = 0;
    CHECK(feed(&client, wire, seal12(&active, plain, 16384, APP, wire), WHOLE) && sink.size == 16384);
    client = active;
    CHECK(!feed(&client, wire, seal12(&active, plain, 16385, APP, wire), WHOLE));
    client = active;
    size = seal_records(&active, (const uint8_t *)"\0\0\0\0", 4, 16384, HANDSHAKE, wire);
    CHECK(!feed(&client, wire, size, WHOLE));
    client = active;
    size = seal_records(&active, (const uint8_t *)"\1\x5a", 2, 16384, ALERT, wire);
    CHECK(!feed(&client, wire, size, WHOLE));
    client = active;
    size = seal_records(&active, (const uint8_t *)"\1\0", 2, 16384, ALERT, wire);
    CHECK(feed(&client, wire, size, WHOLE) && client.phase == TLS_DONE);
}

/* Large transfers both ways and the write limit. */
/* The second connection to a chain computes no signature of the path, and
 * the server's own in both versions as before. */
static void remembered_chains(void)
{
    chain_spec_t spec = {
        .name = HOST, .san = "DNS:tls.example.test", .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature,keyEncipherment", .purpose = "serverAuth",
        .from = now - DAY, .until = now + 90 * DAY,
    };
    tls_peer_t peer = trusting();
    static const int versions[] = {TLS1_3_VERSION, TLS1_2_VERSION};
    for (unsigned v = 0; v < 2; ++v) {
        chain_cert_t fresh;
        REQUIRE(chain_make(&fresh, &spec, &mid));
        config_t c = {.version = versions[v], .groups = "X25519", .cert = &fresh, .extra = &mid,
                      .ciphers = v ? "ECDHE-ECDSA-AES128-GCM-SHA256" : suites13[1]};
        chain_work = verify_work = 0;
        CHECK(connection(&c, &peer, WHOLE));
        unsigned first = verify_work;
        CHECK(chain_work > 10 && first > 10);
        for (unsigned again = 0; again < 2; ++again) {
            chain_work = verify_work = 0;
            CHECK(connection(&c, &peer, WHOLE));
            CHECK_EQ(chain_work, 0);
            CHECK(verify_work > 10 && verify_work + 2 >= first);
        }
        chain_free(&fresh);
    }

    /* 1.3: a flight with a matching Finished, signed by the leaf's key and
     * then by another one. */
    forgery_t f = {.certs = {&servers[RSA2048]}, .count = 1, .signer = servers[RSA2048].key,
                   .salt = 32, .scheme = 0x0804};
    CHECK(forged(&f));
    chain_work = verify_work = 0;
    CHECK(forged(&f) && !chain_work && verify_work);
    f.signer = clients[0].key;
    verify_work = 0;
    /* A signature that is not below the modulus of the leaf is refused before any work, and another
     * key can make such ones. The salt makes each different, so sign until one is below. */
    for (unsigned i = 0; i < 1000 && !verify_work; ++i)
        CHECK(!forged(&f) && !chain_work);
    CHECK(verify_work);

    /* 1.2: the flight again for a client with another random, so only the
     * signature of the key exchange is wrong. */
    CHECK(finish12(flight12_kept, flight12_size));
    chain_work = verify_work = 0;
    CHECK(finish12(flight12_kept, flight12_size) && !chain_work && verify_work);
    hello12.random[5] ^= 1;
    verify_work = 0;
    CHECK(!finish12(flight12_kept, flight12_size) && !chain_work && verify_work);
    hello12.random[5] ^= 1;
}

static void transfers(void)
{
    for (int version = TLS1_2_VERSION; version <= TLS1_3_VERSION; ++version) {
        config_t c = {.version = version,
                      .ciphers = version == TLS1_3_VERSION ? suites13[0] : "ECDHE-ECDSA-AES128-GCM-SHA256",
                      .groups = "X25519", .cert = &servers[EC256], .extra = &mid};
        tls_peer_t peer = trusting();
        server_t s;
        server_open(&s, &c);
        begin(&client, &peer);
        REQUIRE(converse(&s, &client, WHOLE));
        static uint8_t text[100000], back[100000], buffer[1 << 18];
        REQUIRE(RAND_bytes(text, sizeof text) == 1);
        sink.size = 0;
        CHECK_EQ(SSL_write(s.ssl, text, sizeof text), (int)sizeof text);
        size_t size = server_take(&s, buffer, sizeof buffer);
        CHECK(feed(&client, buffer, size, 1000) && sink.size == sizeof text && !memcmp(sink.data, text, sizeof text));
        uint8_t out[TLS_SEND];
        size_t sent = 0;
        for (size_t m = 0; m <= TLS_DATA; m += 23) {
            int n = tls_write(&client, text + sent, m, out);
            CHECK(n > 0 && n <= TLS_SEND);
            REQUIRE(n > 0 && BIO_write(s.in, out, n) == n);
            sent += m;
        }
        size_t got = 0;
        for (int n; got < sent && (n = SSL_read(s.ssl, back + got, (int)(sent - got))) > 0;)
            got += (size_t)n;
        CHECK(got == sent && !memcmp(back, text, sent));
        spare = client;
        CHECK(tls_write(&spare, text, TLS_DATA + 1, out) < 0 && spare.phase == TLS_FAILED);
        server_close(&s);
    }
}

static void names(void)
{
    uint8_t random[64];
    REQUIRE(RAND_bytes(random, sizeof random) == 1);
    static const char *const bad[] = {"", "Tls.example.test", "tls..example.test", ".tls.example.test",
                                      "tls.example.test.", "tls_example.test", "tls example.test",
                                      "*.example.test", "1.2.3.256"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        tls_peer_t peer = trusting();
        peer.name = bad[i];
        CHECK(!tls_begin(&client, &peer, random));
    }
    tls_peer_t peer = trusting();
    peer.ca = NULL;
    CHECK(!tls_begin(&client, &peer, random));
    peer.roots = true;
    CHECK(tls_begin(&client, &peer, random));
    peer = trusting();
    peer.cert = clients[0].der;
    peer.cert_size = clients[0].size;
    CHECK(!tls_begin(&client, &peer, random)); /* a certificate without a key */
    static uint8_t key[4096];
    peer.key = key;
    peer.key_size = private_der(&clients[1], key);
    CHECK(!tls_begin(&client, &peer, random)); /* another certificate's key */
    peer.cert = clients[1].der;
    peer.cert_size = clients[1].size;
    CHECK(tls_begin(&client, &peer, random));
    peer = trusting();
    CHECK(!tls_begin(&client, &peer, (const uint8_t[64]){0}));
    static char longest[255];
    for (size_t i = 0; i < 253; ++i)
        longest[i] = i % 64 == 63 ? '.' : 'a';
    peer.name = longest;
    peer.alpn = true;
    CHECK(tls_begin(&client, &peer, random));
    uint8_t out[TLS_SEND];
    int size = 0;
    while (!size)
        size = tls_poll(&client, out);
    CHECK(size > 0 && size <= TLS_SEND && out[0] == HANDSHAKE && !busy(&client));
    longest[253] = 'a';
    CHECK(!tls_begin(&client, &peer, random));
    tls_clear(&client);
}

/* openssl s_server on 127.0.0.1 with a port the system picks. */
typedef struct {
    pid_t pid;
    int output;
    int port;
} process_t;

static bool spawn_server(process_t *p, char *const *options)
{
    char *argv[40] = {"openssl", "s_server", "-accept", "127.0.0.1:0", "-naccept", "1", "-www"};
    unsigned argc = 7;
    while (*options && argc < 39)
        argv[argc++] = *options++;
    argv[argc] = NULL;
    int pipe_fds[2];
    REQUIRE(!pipe(pipe_fds));
    posix_spawn_file_actions_t actions;
    REQUIRE(!posix_spawn_file_actions_init(&actions));
    REQUIRE(!posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0));
    REQUIRE(!posix_spawn_file_actions_adddup2(&actions, pipe_fds[1], 1));
    REQUIRE(!posix_spawn_file_actions_adddup2(&actions, pipe_fds[1], 2));
    REQUIRE(!posix_spawn_file_actions_addclose(&actions, pipe_fds[0]));
    int error = posix_spawnp(&p->pid, "openssl", &actions, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(pipe_fds[1]);
    p->output = pipe_fds[0];
    p->port = 0;
    if (error) {
        close(p->output);
        return false;
    }
    char text[4096];
    size_t size = 0;
    struct pollfd fd = {p->output, POLLIN, 0};
    while (size < sizeof text - 1 && poll(&fd, 1, 10000) == 1) {
        ssize_t n = read(p->output, text + size, sizeof text - 1 - size);
        if (n <= 0)
            break;
        size += (size_t)n;
        text[size] = 0;
        const char *line = strstr(text, "ACCEPT ");
        const char *end = line ? strchr(line, '\n') : NULL;
        if (end) {
            const char *colon = end;
            while (colon > line && *colon != ':')
                --colon;
            p->port = atoi(colon + 1);
            return p->port > 0;
        }
    }
    int status = 0;
    kill(p->pid, SIGTERM);
    waitpid(p->pid, &status, 0);
    close(p->output);
    if (WIFEXITED(status) && WEXITSTATUS(status) == 127)
        return false;
    printf("openssl s_server did not start:\n%.*s\n", (int)size, text);
    exit(EXIT_FAILURE);
}

static void stop_server(process_t *p)
{
    int status = 0;
    pid_t done = 0;
    for (int i = 0; i < 100 && !(done = waitpid(p->pid, &status, WNOHANG)); ++i)
        usleep(50000);
    if (!done) {
        kill(p->pid, SIGTERM);
        waitpid(p->pid, &status, 0);
    }
    close(p->output);
}

static int dial(int port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    REQUIRE(fd >= 0);
    struct timeval limit = {10, 0};
    REQUIRE(!setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit));
    REQUIRE(!setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof limit));
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    REQUIRE(!connect(fd, (struct sockaddr *)&to, sizeof to));
    return fd;
}

static bool send_all(int fd, const uint8_t *p, size_t n)
{
    while (n) {
        ssize_t sent = send(fd, p, n, 0);
        if (sent <= 0)
            return false;
        p += sent;
        n -= (size_t)sent;
    }
    return true;
}

/* One request over a real socket, then close_notify both ways. */
static bool talk(int fd, const tls_peer_t *peer, const char *request)
{
    uint8_t random[64], out[TLS_SEND], buffer[4096];
    REQUIRE(RAND_bytes(random, sizeof random) == 1);
    sink.size = 0;
    if (!tls_begin(&client, peer, random))
        return false;
    bool sent = false;
    for (unsigned turn = 0; turn < 1000000; ++turn) {
        int n = tls_poll(&client, out);
        if (n < 0 || (n && !send_all(fd, out, (size_t)n)))
            return false;
        if (n || busy(&client))
            continue;
        if (client.phase == TLS_ACTIVE && !sent) {
            n = tls_write(&client, (const uint8_t *)request, strlen(request), out);
            if (n < 0 || !send_all(fd, out, (size_t)n))
                return false;
            sent = true;
            continue;
        }
        if (client.phase == TLS_DONE) {
            n = tls_close(&client, out);
            return n > 0 && send_all(fd, out, (size_t)n);
        }
        ssize_t got = recv(fd, buffer, sizeof buffer, 0);
        if (got <= 0)
            return false;
        for (size_t at = 0; at < (size_t)got;) {
            int used = tls_read(&client, buffer + at, (size_t)got - at, collect, &sink);
            if (used < 0)
                return false;
            for (int m; (m = tls_poll(&client, out)) != 0 || busy(&client);)
                if (m < 0 || (m && !send_all(fd, out, (size_t)m)))
                    return false;
            at += (size_t)used;
        }
    }
    return false;
}

static void loopback(void)
{
    char dir[] = "/tmp/sumios-tls-XXXXXX";
    REQUIRE(mkdtemp(dir));
    static char path[8][600];
    static const char *const files[] = {"rsa.pem", "rsa.key", "ec.pem", "ec.key", "mid.pem", "client-ca.pem",
                                        "client.pem", "client.key"};
    for (size_t i = 0; i < 8; ++i)
        snprintf(path[i], sizeof path[i], "%s/%s", dir, files[i]);
    REQUIRE(chain_write(&servers[RSA2048], path[0], path[1]) && chain_write(&servers[EC256], path[2], path[3]));
    REQUIRE(chain_write(&mid, path[4], NULL) && chain_write(&client_ca, path[5], NULL));
    REQUIRE(chain_write(&clients[3], path[6], path[7]));
    static uint8_t key[4096];
    FILE *f = fopen(path[7], "rb");
    REQUIRE(f);
    size_t key_size = fread(key, 1, sizeof key, f);
    fclose(f);
    int der = tls_pem(key, key_size, NULL);
    REQUIRE(der > 0);

    char *runs[][20] = {
        {"-tls1_3", "-ciphersuites", "TLS_CHACHA20_POLY1305_SHA256", "-groups", "X25519", "-cert", path[0],
         "-key", path[1], NULL},
        {"-tls1_3", "-ciphersuites", "TLS_AES_256_GCM_SHA384", "-groups", "P-256", "-cert", path[2], "-key",
         path[3], "-cert_chain", path[4], "-Verify", "1", "-CAfile", path[5], NULL},
        {"-tls1_2", "-cipher", "ECDHE-ECDSA-AES128-GCM-SHA256", "-groups", "P-256", "-cert", path[2], "-key",
         path[3], "-cert_chain", path[4], "-Verify", "1", "-CAfile", path[5], NULL},
        {"-tls1_2", "-cipher", "ECDHE-RSA-CHACHA20-POLY1305", "-groups", "X25519", "-cert", path[0], "-key",
         path[1], NULL},
    };
    for (unsigned r = 0; r < 4; ++r) {
        process_t server;
        if (!spawn_server(&server, runs[r])) {
            puts("skip  openssl s_server checks: no openssl command on PATH");
            break;
        }
        int fd = dial(server.port);
        tls_peer_t peer = trusting();
        if (r == 1 || r == 2) {
            peer.cert = clients[3].der;
            peer.cert_size = clients[3].size;
            peer.key = key;
            peer.key_size = (size_t)der;
        }
        CHECK(talk(fd, &peer, "GET / HTTP/1.0\r\nHost: tls.example.test\r\n\r\n"));
        static const char ok[] = "HTTP/1.0 200 ok\r\n";
        CHECK(sink.size > sizeof ok && !memcmp(sink.data, ok, sizeof ok - 1));
        CHECK_EQ(client.phase, TLS_CLOSED);
        handshakes += client.phase == TLS_CLOSED;
        close(fd);
        stop_server(&server);
    }
    for (size_t i = 0; i < 8; ++i)
        unlink(path[i]);
    rmdir(dir);
}

static void make(chain_cert_t *out, chain_spec_t spec, const chain_cert_t *issuer)
{
    REQUIRE(chain_make(out, &spec, issuer));
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS test root", .basic = "critical,CA:TRUE",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
    make(&root, authority, NULL);
    authority.name = "SumiOS test intermediate";
    authority.bits = 0;
    authority.curve = 384;
    authority.digest = 384;
    make(&mid, authority, &root);
    authority.name = "SumiOS client CA";
    authority.curve = 0;
    authority.digest = 0;
    make(&client_ca, authority, NULL);
    chain_spec_t service = {
        .name = HOST, .san = "DNS:tls.example.test", .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature,keyEncipherment", .purpose = "serverAuth",
        .from = now - DAY, .until = now + 90 * DAY,
    };
    static const int bits[] = {2048, 3072, 4096, 0, 0};
    for (unsigned i = 0; i < SERVERS; ++i) {
        service.bits = bits[i];
        service.curve = i == EC384 ? 384 : 0;
        make(&servers[i], service, i == EC256 ? &mid : &root);
    }
    chain_spec_t person = {
        .name = "SumiOS card", .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature",
        .purpose = "clientAuth", .from = now - DAY, .until = now + 90 * DAY,
    };
    for (unsigned i = 0; i < 4; ++i) {
        person.bits = i < 3 ? bits[i] : 0;
        person.key = i == 2 ? servers[RSA4096].key : NULL;
        make(&clients[i], person, &client_ca);
    }
    person.key = NULL;
    person.bits = 2048;
    make(&stranger, person, NULL);

    names();
    matrix13();
    matrix12();
    client_certificates();
    options();
    robust13();
    retries();
    key_updates();
    robust12();
    remembered_chains();
    transfers();
    loopback();

    chain_free(&root);
    chain_free(&mid);
    chain_free(&client_ca);
    chain_free(&stranger);
    for (unsigned i = 0; i < SERVERS; ++i)
        chain_free(&servers[i]);
    for (unsigned i = 0; i < 4; ++i)
        chain_free(&clients[i]);
    if (!test_failures)
        printf("TLS 1.3 and TLS 1.2 with OpenSSL pass: %u connections\n", handshakes);
    TEST_END();
}
