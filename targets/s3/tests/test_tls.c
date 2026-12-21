/* Full handshakes of the TLS client: against OpenSSL in memory, where
 * the server's flight can be cut, changed and sealed again, and against
 * a local openssl s_server on 127.0.0.1. */
#include "test.h"
#include "tls_chain.h"
#include "../tls/client.c"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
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
enum { DAY = 86400 };
static const char HOST[] = "tls.example.test";
static int64_t now;
static chain_cert_t ca, leaf, other_ca, other_leaf;
static uint8_t pin[32];

typedef struct {
    uint8_t data[65536];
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

/* OpenSSL as the server, through memory buffers. */
typedef struct {
    SSL_CTX *ctx;
    SSL *ssl;
    BIO *in, *out;
} server_t;

static uint8_t logged[32];
static bool have_logged;

static void keylog(const SSL *ssl, const char *line)
{
    (void)ssl;
    static const char name[] = "SERVER_HANDSHAKE_TRAFFIC_SECRET ";
    const char *hex = strncmp(line, name, sizeof name - 1) ? NULL : strchr(line + sizeof name - 1, ' ');
    if (!hex || strlen(hex + 1) != 64)
        return;
    for (unsigned i = 0; i < 32; ++i) {
        unsigned v = 0;
        REQUIRE(sscanf(hex + 1 + 2 * i, "%2x", &v) == 1);
        logged[i] = v;
    }
    have_logged = true;
}

static void server_open(server_t *s, const chain_cert_t *cert, const chain_cert_t *issuer)
{
    s->ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(s->ctx);
    REQUIRE(SSL_CTX_set_min_proto_version(s->ctx, TLS1_3_VERSION));
    REQUIRE(SSL_CTX_set_max_proto_version(s->ctx, TLS1_3_VERSION));
    REQUIRE(SSL_CTX_set_ciphersuites(s->ctx, "TLS_CHACHA20_POLY1305_SHA256"));
    REQUIRE(SSL_CTX_set1_groups_list(s->ctx, "X25519"));
    REQUIRE(SSL_CTX_use_certificate(s->ctx, cert->cert) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey(s->ctx, cert->key) == 1);
    REQUIRE(SSL_CTX_add1_chain_cert(s->ctx, issuer->cert));
    REQUIRE(SSL_CTX_set_num_tickets(s->ctx, 2));
    SSL_CTX_set_keylog_callback(s->ctx, keylog);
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
        size += n;
    REQUIRE(!BIO_ctrl_pending(s->out));
    return size;
}

/* The client under test. Its output goes to outbound when that is set. */
static tls_client_t client, saved_hello, saved_keys, spare;
static BIO *outbound;

static bool pump(tls_client_t *t)
{
    uint8_t out[TLS_SEND];
    for (unsigned i = 0; i < 200; ++i) {
        int n = tls_poll(t, out);
        if (n < 0)
            return false;
        if (n && outbound)
            REQUIRE(BIO_write(outbound, out, n) == n);
        if (!n && t->phase != TLS_PUBLIC && t->phase != TLS_SHARED)
            return true;
    }
    return false;
}

/* Bytes in pieces of at most chunk. False once the client gives up. */
static bool feed(tls_client_t *t, const uint8_t *p, size_t n, size_t chunk)
{
    for (size_t at = 0; at < n;) {
        size_t m = n - at < chunk ? n - at : chunk;
        int used = tls_read(t, p + at, m, collect, &sink);
        if (used < 0)
            return false;
        at += used;
        if (!pump(t))
            return false;
    }
    return true;
}

typedef struct {
    server_t server;
    uint8_t flight[16384];
    size_t size, hello;
    uint8_t secret[32];
} session_t;
static session_t session;

/* Up to the server's first flight. Keeps the client before and after
 * the ServerHello, so later checks can start again from either point. */
static void start(session_t *s, const chain_cert_t *cert, const chain_cert_t *issuer, const char *host)
{
    static const char *name;
    name = host;
    server_open(&s->server, cert, issuer);
    uint8_t random[64];
    REQUIRE(RAND_bytes(random, sizeof random) == 1);
    tls_peer_t peer = {name, (const uint8_t (*)[32])pin, 1, now};
    REQUIRE(tls_begin(&client, &peer, random));
    outbound = s->server.in;
    REQUIRE(pump(&client) && client.phase == TLS_HELLO);
    have_logged = false;
    REQUIRE(SSL_do_handshake(s->server.ssl) == -1);
    REQUIRE(SSL_get_error(s->server.ssl, -1) == SSL_ERROR_WANT_READ);
    s->size = server_take(&s->server, s->flight, sizeof s->flight);
    REQUIRE(have_logged && s->size > 5 && s->flight[0] == HANDSHAKE);
    memcpy(s->secret, logged, 32);
    s->hello = 5 + word(s->flight + 3);
    if (s->flight[s->hello] == 20)
        s->hello += 6;
    saved_hello = client;
    outbound = NULL;
    REQUIRE(feed(&client, s->flight, s->hello, s->hello) && client.phase == TLS_OPTIONS);
    saved_keys = client;
    client = saved_hello;
}

static bool accepted(void)
{
    return client.phase == TLS_ACTIVE;
}

/* Starting just after the ServerHello. */
static bool from_keys(const uint8_t *wire, size_t n, size_t chunk)
{
    client = saved_keys;
    outbound = NULL;
    return feed(&client, wire, n, chunk) && accepted();
}

static bool from_hello(const uint8_t *wire, size_t n, size_t chunk)
{
    client = saved_hello;
    outbound = NULL;
    return feed(&client, wire, n, chunk) && accepted();
}

/* The handshake bytes inside the server's encrypted records. */
static size_t unseal(const session_t *s, uint8_t *plain)
{
    static uint8_t body[TLS_WIRE];
    tls_traffic_t k;
    keys(&k, s->secret);
    const uint8_t *p = s->flight + s->hello;
    size_t n = s->size - s->hello, out = 0;
    for (size_t at = 0; at < n;) {
        REQUIRE(n - at >= 5);
        size_t size = word(p + at + 3);
        REQUIRE(n - at - 5 >= size && p[at] == APP && size >= 17 && size <= sizeof body);
        uint8_t iv[12];
        memcpy(body, p + at + 5, size);
        REQUIRE(nonce(&k, iv));
        REQUIRE(tls_chacha_open(k.key, iv, p + at, body, size - 16, body + size - 16));
        size_t inner = size - 16;
        while (inner && !body[inner - 1])
            --inner;
        REQUIRE(inner > 1 && body[inner - 1] == HANDSHAKE);
        memcpy(plain + out, body, inner - 1);
        out += inner - 1;
        at += 5 + size;
    }
    return out;
}

/* Seal handshake bytes again, in records of at most piece bytes. */
static size_t reseal(const session_t *s, const uint8_t *plain, size_t n, size_t piece, uint8_t type,
                     size_t padding, uint8_t *wire)
{
    tls_traffic_t k;
    keys(&k, s->secret);
    size_t out = 0, at = 0;
    do {
        size_t m = n - at < piece ? n - at : piece, inner = m + 1 + padding;
        uint8_t *r = wire + out, iv[12];
        r[0] = APP;
        put(r + 1, 0x303);
        put(r + 3, inner + 16);
        memcpy(r + 5, plain + at, m);
        r[5 + m] = type;
        memset(r + 6 + m, 0, padding);
        REQUIRE(nonce(&k, iv));
        tls_chacha_seal(k.key, iv, r, r + 5, inner, r + 5 + inner);
        out += 5 + inner + 16;
        at += m;
    } while (at < n);
    return out;
}

static uint8_t plain[16384], changed[16384 + 64], wire[1 << 18];

/* Messages of the encrypted flight: offsets and count. */
static size_t split(const uint8_t *p, size_t n, size_t at[8])
{
    size_t count = 0;
    for (size_t i = 0; i < n && count < 8; i += 4 + length(p + i + 1))
        at[count++] = i;
    at[count] = n;
    return count;
}

static bool try_plain(const uint8_t *p, size_t n)
{
    return from_keys(wire, reseal(&session, p, n, 16384, HANDSHAKE, 0, wire), 1 << 20);
}

static void handshake_messages(void)
{
    size_t n = unseal(&session, plain), at[9];
    size_t count = split(plain, n, at);
    CHECK_EQ(count, 4);
    static const uint8_t types[] = {8, 11, 15, 20};
    for (size_t i = 0; i < count && i < 4; ++i)
        CHECK_EQ(plain[at[i]], types[i]);

    /* Sealed again as it was, in records of any size, it still passes. */
    static const size_t pieces[] = {1, 2, 3, 4, 5, 100, 1000, 4096, 16384};
    for (size_t i = 0; i < sizeof pieces / sizeof *pieces; ++i) {
        size_t size = reseal(&session, plain, n, pieces[i], HANDSHAKE, 0, wire);
        CHECK(from_keys(wire, size, 1 << 20));
        CHECK(from_keys(wire, size, 7));
    }
    CHECK(from_keys(wire, reseal(&session, plain, n, 16384, HANDSHAKE, 300, wire), 1 << 20));
    CHECK(from_keys(wire, reseal(&session, plain, 4, 16384, HANDSHAKE, 16385 - 5, wire), 1 << 20) ||
          client.phase == TLS_OPTIONS);
    /* RFC 8446 section 5.4: padding counts towards the 2^14 + 1 limit. */
    client = saved_keys;
    CHECK(!feed(&client, wire, reseal(&session, plain, 4, 16384, HANDSHAKE, 16385 - 4, wire), 1 << 20));
    client = saved_keys;
    CHECK(!feed(&client, wire, reseal(&session, plain, 0, 16384, HANDSHAKE, 0, wire), 1 << 20));
    client = saved_keys;
    CHECK(!feed(&client, wire, reseal(&session, plain, 0, 16384, 0, 40, wire), 1 << 20));
    static const uint8_t others[] = {APP, ALERT, 20, 24, 255};
    for (size_t i = 0; i < sizeof others; ++i)
        CHECK(!from_keys(wire, reseal(&session, plain, n, 16384, others[i], 0, wire), 1 << 20));

    /* Each message cut short, with its length written to match. */
    for (size_t i = 0; i < count; ++i) {
        size_t body = at[i + 1] - at[i] - 4;
        for (size_t size = 0; size < body; ++size) {
            memcpy(changed, plain, at[i] + 4 + size);
            changed[at[i] + 1] = size >> 16;
            put(changed + at[i] + 2, size);
            memcpy(changed + at[i] + 4 + size, plain + at[i + 1], n - at[i + 1]);
            CHECK(!try_plain(changed, n - body + size));
        }
        /* Lengths that say more or less than the message holds. */
        static const long deltas[] = {-4, -2, -1, 1, 2, 255, 4096, 16384, 1 << 20};
        for (size_t d = 0; d < sizeof deltas / sizeof *deltas; ++d) {
            long size = (long)body + deltas[d];
            if (size < 0)
                continue;
            memcpy(changed, plain, n);
            changed[at[i] + 1] = size >> 16;
            put(changed + at[i] + 2, size);
            CHECK(!try_plain(changed, n));
        }
        /* Each message left out, sent twice, or followed by a stranger. */
        memcpy(changed, plain, at[i]);
        memcpy(changed + at[i], plain + at[i + 1], n - at[i + 1]);
        CHECK(!try_plain(changed, n - (at[i + 1] - at[i])));
        memcpy(changed, plain, at[i + 1]);
        memcpy(changed + at[i + 1], plain + at[i], n - at[i]);
        CHECK(!try_plain(changed, n + at[i + 1] - at[i]));
        static const uint8_t strangers[][4] = {{99, 0, 0, 0}, {13, 0, 0, 0}, {4, 0, 0, 0}, {24, 0, 0, 0}};
        for (size_t k = 0; k < sizeof strangers / sizeof *strangers; ++k) {
            memcpy(changed, plain, at[i]);
            memcpy(changed + at[i], strangers[k], 4);
            memcpy(changed + at[i] + 4, plain + at[i], n - at[i]);
            CHECK(!try_plain(changed, n + 4));
        }
    }
    /* Nothing may follow Finished under the handshake keys. */
    for (size_t extra = 1; extra <= 5; ++extra) {
        memcpy(changed, plain, n);
        memcpy(changed + n, "\4\0\0\1\0", extra);
        CHECK(!try_plain(changed, n + extra));
    }
    /* Certificate and EncryptedExtensions swapped. */
    memcpy(changed, plain + at[1], at[2] - at[1]);
    memcpy(changed + at[2] - at[1], plain, at[1]);
    memcpy(changed + at[2], plain + at[2], n - at[2]);
    CHECK(!try_plain(changed, n));

    /* Every byte with one bit changed. */
    for (size_t i = 0; i < n; ++i) {
        memcpy(changed, plain, n);
        changed[i] ^= 1u << (i % 8);
        CHECK(!try_plain(changed, n));
    }
    CHECK(try_plain(plain, n));
}

/* The test holds the server's handshake secret, so it can write a whole
 * flight that the record layer and Finished accept, as an attacker with
 * its own key share could. Only the certificates and the signature
 * stand in the way. */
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
    out[0] = type;
    out[1] = size >> 16;
    put(out + 2, size);
    memcpy(out + 4, body, size);
    return 4 + size;
}

static bool forged(const forgery_t *f)
{
    static uint8_t body[16384];
    size_t n = 0, size = 0;
    body[0] = f->extensions_size >> 8;
    body[1] = f->extensions_size;
    if (f->extensions_size)
        memcpy(body + 2, f->extensions, f->extensions_size);
    n += append(changed + n, 8, body, 2 + f->extensions_size);

    body[0] = f->context;
    size = 4;
    for (size_t i = 0; i < f->count; ++i) {
        const chain_cert_t *c = f->certs[i];
        body[size] = c->size >> 16;
        put(body + size + 1, c->size);
        memcpy(body + size + 3, c->der, c->size);
        size += 3 + c->size;
        put(body + size, f->entry_extension && !i ? 4 : 0);
        size += 2;
        if (f->entry_extension && !i) {
            memcpy(body + size, "\0\5\0\0", 4);
            size += 4;
        }
    }
    body[1] = (size - 4) >> 16;
    put(body + 2, size - 4);
    n += append(changed + n, 11, body, size);

    s3_sha256_t transcript = saved_keys.transcript;
    s3_sha256_add(&transcript, changed, n);
    static const char context[] = "TLS 1.3, server CertificateVerify";
    uint8_t content[64 + sizeof context + 32];
    memset(content, 32, 64);
    memcpy(content + 64, context, sizeof context);
    s3_sha256_t copy = transcript;
    s3_sha256_end(&copy, content + 64 + sizeof context);
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    EVP_PKEY_CTX *ctx = NULL;
    size = 512;
    REQUIRE(md && EVP_DigestSignInit(md, &ctx, EVP_sha256(), NULL, f->signer) == 1);
    if (f->scheme == 0x804) {
        REQUIRE(EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_PSS_PADDING) == 1);
        REQUIRE(EVP_PKEY_CTX_set_rsa_pss_saltlen(ctx, f->salt) == 1);
    }
    REQUIRE(EVP_DigestSign(md, body + 4, &size, content, sizeof content) == 1);
    EVP_MD_CTX_free(md);
    put(body, f->scheme);
    put(body + 2, size);
    size_t proof_at = n;
    n += append(changed + n, 15, body, 4 + size);
    s3_sha256_add(&transcript, changed + proof_at, n - proof_at);

    uint8_t key[32], hash[32];
    expand(session.secret, "finished", NULL, key, 32);
    s3_sha256_end(&transcript, hash);
    tls_hmac(key, hash, 32, body);
    n += append(changed + n, 20, body, 32);
    return try_plain(changed, n);
}

static void forgeries(void)
{
    static const uint8_t named[] = {0, 0, 0, 0}, groups[] = {0, 10, 0, 4, 0, 2, 0, 29};
    static const uint8_t alpn[] = {0, 16, 0, 5, 0, 3, 2, 'h', '2'}, twice[] = {0, 0, 0, 0, 0, 0, 0, 0};
    forgery_t good = {.certs = {&leaf, &ca}, .count = 2, .signer = leaf.key, .salt = 32, .scheme = 0x804};
    forgery_t f = good;
    CHECK(forged(&f));
    f.extensions = named;
    f.extensions_size = sizeof named;
    CHECK(forged(&f));
    f.extensions = groups;
    f.extensions_size = sizeof groups;
    CHECK(forged(&f));
    f.extensions = alpn;
    f.extensions_size = sizeof alpn;
    CHECK(!forged(&f));
    f.extensions = twice;
    f.extensions_size = sizeof twice;
    CHECK(!forged(&f));

    /* Extra certificates after the issuer are ignored; fewer are refused. */
    f = good;
    f.certs[2] = &other_ca;
    f.count = 3;
    CHECK(forged(&f));
    f.count = 1;
    CHECK(!forged(&f));
    f.count = 0;
    CHECK(!forged(&f));
    f = good;
    f.certs[0] = &ca;
    f.certs[1] = &leaf;
    CHECK(!forged(&f));
    f = good;
    f.context = 1;
    CHECK(!forged(&f));
    f = good;
    f.entry_extension = true;
    CHECK(!forged(&f));

    /* The signature must come from the leaf's key, as RSA-PSS with a
     * 32-byte salt. */
    f = good;
    f.signer = other_leaf.key;
    CHECK(!forged(&f));
    f.signer = ca.key;
    CHECK(!forged(&f));
    f = good;
    f.salt = 20;
    CHECK(!forged(&f));
    f = good;
    f.scheme = 0x401;
    CHECK(!forged(&f));

    /* A valid chain for the same name from an issuer that is not pinned,
     * or with the pinned issuer sent next to it. */
    f = good;
    f.certs[0] = &other_leaf;
    f.certs[1] = &other_ca;
    f.signer = other_leaf.key;
    CHECK(!forged(&f));
    f.certs[1] = &ca;
    CHECK(!forged(&f));
}

static void records(void)
{
    const uint8_t *rest = session.flight + session.hello;
    size_t n = session.size - session.hello, hello = 5 + word(session.flight + 3);
    static uint8_t copy[16384 + 64];

    /* Whole and byte by byte. */
    CHECK(from_hello(session.flight, session.size, 1 << 20));
    CHECK(from_hello(session.flight, session.size, 1));
    CHECK(from_keys(rest, n, 1));

    /* Cut anywhere, the client waits and never finishes. */
    for (size_t size = 0; size < hello; ++size) {
        CHECK(!from_hello(session.flight, size, 1 << 20));
        CHECK_EQ(client.phase, TLS_HELLO);
    }
    for (size_t size = 0; size < n; ++size)
        CHECK(!from_keys(rest, size, 1 << 20));

    /* Any bit changed fails, after the ServerHello at the latest on the AEAD. */
    for (size_t i = 0; i < n; ++i) {
        memcpy(copy, rest, n);
        copy[i] ^= 1u << (i % 8);
        CHECK(!from_keys(copy, n, 1 << 20));
    }
    for (size_t i = 0; i < session.hello; ++i) {
        memcpy(copy, session.flight, session.size);
        copy[i] ^= 1u << (i % 8);
        CHECK(!from_hello(copy, session.size, 1 << 20));
    }

    /* Oversized record headers. */
    memcpy(copy, rest, n);
    put(copy + 3, TLS_WIRE + 1);
    client = saved_keys;
    CHECK(!feed(&client, copy, n, 1 << 20) && client.phase == TLS_FAILED);
    put(copy + 3, 0);
    client = saved_keys;
    CHECK(!feed(&client, copy, n, 1 << 20) && client.phase == TLS_FAILED);
    memcpy(copy, session.flight, session.size);
    put(copy + 3, 0xffff);
    client = saved_hello;
    CHECK(!feed(&client, copy, session.size, 1 << 20) && client.phase == TLS_FAILED);
    /* A plaintext record over 2^14 bytes, even though it fits. */
    static uint8_t big[5 + 16385];
    memcpy(big, session.flight, hello);
    memset(big + hello, 0, sizeof big - hello);
    put(big + 3, 16385);
    client = saved_hello;
    CHECK(!feed(&client, big, sizeof big, 1 << 20) && client.phase == TLS_FAILED);
    /* Wrong record versions and types. */
    memcpy(copy, session.flight, session.size);
    put(copy + 1, 0x301);
    CHECK(!from_hello(copy, session.size, 1 << 20));
    memcpy(copy, rest, n);
    copy[0] = HANDSHAKE;
    CHECK(!from_keys(copy, n, 1 << 20));

    /* The ServerHello split over two records. */
    size_t cut = 20;
    memcpy(copy, session.flight, 5 + cut);
    put(copy + 3, cut);
    memcpy(copy + 5 + cut, session.flight, 5);
    put(copy + 5 + cut + 3, hello - 5 - cut);
    memcpy(copy + 10 + cut, session.flight + 5 + cut, session.size - 5 - cut);
    CHECK(from_hello(copy, session.size + 5, 1 << 20));
    /* Compatibility ChangeCipherSpec records are dropped, odd ones refused. */
    static const uint8_t change[6] = {20, 3, 3, 0, 1, 1};
    memcpy(copy, change, 6);
    memcpy(copy + 6, session.flight, session.size);
    CHECK(from_hello(copy, session.size + 6, 1 << 20));
    memcpy(copy, session.flight, hello);
    memcpy(copy + hello, change, 6);
    memcpy(copy + hello + 6, session.flight + hello, session.size - hello);
    CHECK(from_hello(copy, session.size + 6, 1 << 20));
    copy[hello + 5] = 2;
    CHECK(!from_hello(copy, session.size + 6, 1 << 20));
    memcpy(copy, change, 6);
    put(copy + 3, 2);
    copy[6] = 1;
    memcpy(copy + 7, session.flight, session.size);
    CHECK(!from_hello(copy, session.size + 7, 1 << 20));
    /* Handshake bytes may not run on past a change of keys. */
    for (size_t extra = 1; extra <= 5; ++extra) {
        memcpy(copy, session.flight, hello);
        memcpy(copy + hello, "\10\0\0\2\0", extra);
        put(copy + 3, hello - 5 + extra);
        memcpy(copy + hello + extra, session.flight + hello, session.size - hello);
        CHECK(!from_hello(copy, session.size + extra, 1 << 20));
    }
    /* A plaintext alert during the handshake. */
    static const uint8_t alert[7] = {ALERT, 3, 3, 0, 2, 2, 40};
    CHECK(!from_hello(alert, sizeof alert, 1 << 20) && client.phase == TLS_FAILED);
}

/* Moves server output to the client until neither has anything to say. */
static bool settle(server_t *s)
{
    static uint8_t buffer[1 << 17];
    size_t n = server_take(s, buffer, sizeof buffer);
    outbound = s->in;
    return feed(&client, buffer, n, 1 << 20);
}

static void conversation(void)
{
    server_t *s = &session.server;
    client = saved_hello;
    outbound = s->in;
    sink.size = 0;
    CHECK(feed(&client, session.flight, session.size, 1 << 20) && accepted());
    CHECK_EQ(SSL_do_handshake(s->ssl), 1);
    CHECK(settle(s) && accepted());
    CHECK_EQ(sink.size, 0);

    /* Large replies arrive in full-size records. */
    static uint8_t text[40000], back[40000];
    REQUIRE(RAND_bytes(text, sizeof text) == 1);
    CHECK_EQ(SSL_write(s->ssl, text, sizeof text), (int)sizeof text);
    CHECK(settle(s) && sink.size == sizeof text && !memcmp(sink.data, text, sizeof text));

    /* Requests go out in records of at most TLS_SEND bytes. */
    uint8_t out[TLS_SEND];
    size_t sent = 0;
    for (size_t size = 0; size <= TLS_SEND - 22; size += 49) {
        int n = tls_write(&client, text + sent, size, out);
        CHECK_EQ(n, (int)size + 22);
        REQUIRE(n > 0 && BIO_write(s->in, out, n) == n);
        sent += size;
    }
    size_t got = 0;
    for (int n; got < sent && (n = SSL_read(s->ssl, back + got, (int)(sent - got))) > 0;)
        got += n;
    CHECK(got == sent && !memcmp(back, text, sent));
    spare = client;
    CHECK(tls_write(&spare, text, TLS_SEND - 21, out) < 0 && spare.phase == TLS_FAILED);

    /* A replayed or reordered record breaks the connection. */
    CHECK_EQ(SSL_write(s->ssl, "one", 3), 3);
    size_t first = server_take(s, wire, sizeof wire);
    spare = client;
    CHECK(feed(&spare, wire, first, 1 << 20));
    CHECK(!feed(&spare, wire, first, 1 << 20));
    spare = client;
    static const uint8_t change[6] = {20, 3, 3, 0, 1, 1};
    CHECK(!feed(&spare, change, sizeof change, 1 << 20));
    sink.size = 0;
    CHECK(feed(&client, wire, first, 1 << 20) && sink.size == 3);

    /* Both sides close with close_notify. */
    CHECK_EQ(SSL_shutdown(s->ssl), 0);
    CHECK(settle(s) && client.phase == TLS_DONE);
    CHECK(tls_read(&client, change, 1, collect, &sink) < 0);
    int n = tls_close(&client, out);
    CHECK_EQ(n, 24);
    REQUIRE(n > 0 && BIO_write(s->in, out, n) == n);
    CHECK_EQ(SSL_read(s->ssl, back, 1), 0);
    CHECK_EQ(SSL_get_error(s->ssl, 0), SSL_ERROR_ZERO_RETURN);
    CHECK_EQ(client.phase, TLS_CLOSED);
    CHECK(tls_equal((const uint8_t *)&client.write, (const uint8_t[sizeof client.write]){0},
                    sizeof client.write));
}

/* KeyUpdate is outside the profile and ends the connection. */
static void key_update(void)
{
    server_t *s = &session.server;
    client = saved_hello;
    outbound = s->in;
    CHECK(feed(&client, session.flight, session.size, 1 << 20) && accepted());
    CHECK_EQ(SSL_do_handshake(s->ssl), 1);
    CHECK(settle(s) && accepted());
    CHECK(SSL_key_update(s->ssl, SSL_KEY_UPDATE_NOT_REQUESTED));
    CHECK_EQ(SSL_write(s->ssl, "x", 1), 1);
    CHECK(!settle(s) && client.phase == TLS_FAILED);
}

static void refused(const chain_cert_t *cert, const chain_cert_t *issuer, const char *host)
{
    start(&session, cert, issuer, host);
    CHECK(!from_hello(session.flight, session.size, 1 << 20));
    CHECK_EQ(client.phase, TLS_FAILED);
    server_close(&session.server);
}

static void names(void)
{
    uint8_t random[64];
    REQUIRE(RAND_bytes(random, sizeof random) == 1);
    static const char *const bad[] = {"", "Tls.example.test", "tls..example.test", ".tls.example.test",
                                      "tls.example.test.", "tls_example.test", "tls example.test",
                                      "*.example.test"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        tls_peer_t peer = {bad[i], (const uint8_t (*)[32])pin, 1, now};
        CHECK(!tls_begin(&client, &peer, random));
    }
    static char longest[255];
    for (size_t i = 0; i < 253; ++i)
        longest[i] = i % 64 == 63 ? '.' : 'a';
    tls_peer_t peer = {longest, (const uint8_t (*)[32])pin, 1, now};
    CHECK(tls_begin(&client, &peer, random));
    uint8_t out[TLS_SEND];
    int n = 0;
    while (!n)
        n = tls_poll(&client, out);
    CHECK(n > 0 && n <= TLS_SEND);
    longest[253] = 'a';
    CHECK(!tls_begin(&client, &peer, random));
    longest[253] = 0;
    longest[63] = 'a';
    CHECK(!tls_begin(&client, &peer, random));
    tls_clear(&client);
}

/* openssl s_server on 127.0.0.1 with a port the system picks. */
typedef struct {
    pid_t pid;
    int output;
    int port;
} process_t;

static bool spawn_server(process_t *p, const char *dir, const char *cert, const char *chain)
{
    char cert_path[512], key_path[512], chain_path[512];
    snprintf(cert_path, sizeof cert_path, "%s/%s.pem", dir, cert);
    snprintf(key_path, sizeof key_path, "%s/%s.key", dir, cert);
    snprintf(chain_path, sizeof chain_path, "%s/%s.pem", dir, chain);
    char *argv[] = {"openssl", "s_server", "-accept", "127.0.0.1:0", "-naccept", "1", "-tls1_3",
                    "-ciphersuites", "TLS_CHACHA20_POLY1305_SHA256", "-groups", "X25519",
                    "-cert", cert_path, "-key", key_path, "-cert_chain", chain_path, "-www", NULL};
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
        size += n;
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
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons(port)};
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
        n -= sent;
    }
    return true;
}

/* One request over a real socket, then close_notify both ways. */
static bool talk(int fd, const char *request)
{
    uint8_t random[64], out[TLS_SEND], buffer[4096];
    REQUIRE(RAND_bytes(random, sizeof random) == 1);
    tls_peer_t peer = {HOST, (const uint8_t (*)[32])pin, 1, now};
    sink.size = 0;
    if (!tls_begin(&client, &peer, random))
        return false;
    bool sent = false;
    for (unsigned turn = 0; turn < 100000; ++turn) {
        int n = tls_poll(&client, out);
        if (n < 0 || (n && !send_all(fd, out, n)))
            return false;
        if (n || client.phase == TLS_PUBLIC || client.phase == TLS_SHARED)
            continue;
        if (client.phase == TLS_ACTIVE && !sent) {
            n = tls_write(&client, (const uint8_t *)request, strlen(request), out);
            if (n < 0 || !send_all(fd, out, n))
                return false;
            sent = true;
            continue;
        }
        if (client.phase == TLS_DONE) {
            n = tls_close(&client, out);
            return n > 0 && send_all(fd, out, n);
        }
        ssize_t got = recv(fd, buffer, sizeof buffer, 0);
        if (got <= 0)
            return false;
        for (size_t at = 0; at < (size_t)got;) {
            int used = tls_read(&client, buffer + at, got - at, collect, &sink);
            if (used < 0)
                return false;
            n = used ? 0 : tls_poll(&client, out);
            if (n < 0 || (n && !send_all(fd, out, n)))
                return false;
            at += used;
        }
    }
    return false;
}

static void loopback(void)
{
    char dir[] = "/tmp/sumios-tls-XXXXXX";
    REQUIRE(mkdtemp(dir));
    static const char *const files[] = {"leaf.pem", "leaf.key", "ca.pem", "other.pem", "other.key",
                                        "other-ca.pem"};
    char path[6][512];
    for (size_t i = 0; i < 6; ++i)
        snprintf(path[i], sizeof path[i], "%s/%s", dir, files[i]);
    REQUIRE(chain_write(&leaf, path[0], path[1]) && chain_write(&ca, path[2], NULL));
    REQUIRE(chain_write(&other_leaf, path[3], path[4]) && chain_write(&other_ca, path[5], NULL));

    process_t server;
    if (!spawn_server(&server, dir, "leaf", "ca")) {
        puts("skip  openssl s_server checks: no openssl command on PATH");
    } else {
        int fd = dial(server.port);
        CHECK(talk(fd, "GET / HTTP/1.0\r\nHost: tls.example.test\r\n\r\n"));
        static const char ok[] = "HTTP/1.0 200 ok\r\n";
        CHECK(sink.size > sizeof ok && !memcmp(sink.data, ok, sizeof ok - 1));
        CHECK_EQ(client.phase, TLS_CLOSED);
        close(fd);
        stop_server(&server);

        /* The same name with another chain is refused. */
        REQUIRE(spawn_server(&server, dir, "other", "other-ca"));
        fd = dial(server.port);
        CHECK(!talk(fd, "GET / HTTP/1.0\r\n\r\n"));
        CHECK_EQ(client.phase, TLS_FAILED);
        CHECK_EQ(sink.size, 0);
        close(fd);
        stop_server(&server);
    }
    for (size_t i = 0; i < 6; ++i)
        unlink(path[i]);
    rmdir(dir);
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    now = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = now - 30 * DAY, .until = now + 365 * DAY, .bits = 2048,
    };
    chain_spec_t service = {
        .name = HOST, .san = "DNS:tls.example.test", .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature,keyEncipherment", .purpose = "serverAuth",
        .from = now - DAY, .until = now + 90 * DAY, .bits = 2048,
    };
    REQUIRE(chain_make(&ca, &authority, NULL) && chain_make(&leaf, &service, &ca));
    authority.name = "SumiOS other CA";
    REQUIRE(chain_make(&other_ca, &authority, NULL) && chain_make(&other_leaf, &service, &other_ca));
    tls_hash(ca.der, ca.size, pin);

    names();
    start(&session, &leaf, &ca, HOST);
    handshake_messages();
    forgeries();
    records();
    conversation();
    server_close(&session.server);
    start(&session, &leaf, &ca, HOST);
    key_update();
    server_close(&session.server);
    refused(&other_leaf, &other_ca, HOST);
    refused(&other_leaf, &ca, HOST);
    refused(&leaf, &ca, "other.example.test");
    loopback();

    chain_free(&ca);
    chain_free(&leaf);
    chain_free(&other_ca);
    chain_free(&other_leaf);
    if (!test_failures)
        puts("TLS handshakes with OpenSSL pass");
    TEST_END();
}
