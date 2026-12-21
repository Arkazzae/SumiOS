/* The TLS client on top of ip_tcp. A second stack on a lossy wire runs
 * OpenSSL as the server through memory buffers. Shows the glue an app
 * needs: room for TLS_SEND bytes before tls_poll or tls_write, and
 * tls_read straight from ip_tcp_peek. Nothing leaves the process. */
#include "ip_wire.h"
#include "test.h"
#include "tls_chain.h"
#include "../tls/client.h"
#include "../tls/crypto.h"
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <time.h>

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

enum { DAY = 86400, ANSWER = 40000 };
static const char HOST[] = "tls.example.test";
static const uint8_t MACS[2][6] = {{2, 0, 0, 0, 0, 0xa}, {2, 0, 0, 0, 0, 0xb}};
static const uint32_t ADDRESS[2] = {0xc0a80001, 0xc0a80002};

static wire_t wires[2];
static ip_stack_t stacks[2];
static uint32_t now = 1000, rng = 99;

static uint32_t next_random(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void carry(wire_t *from, wire_t *to, unsigned loss)
{
    uint8_t f[1600];
    for (unsigned n; (n = wire_take(from, f));) {
        if (next_random() % 100 < loss)
            continue;
        wire_put(to, f, n);
    }
}

typedef struct {
    uint8_t data[ANSWER + 1024];
    size_t size;
} sink_t;

static bool collect(void *context, const uint8_t *p, size_t n)
{
    sink_t *s = context;
    if (n > sizeof s->data - s->size)
        return false;
    memcpy(s->data + s->size, p, n);
    s->size += n;
    return true;
}

static void session(unsigned loss, const uint8_t pin[32], const chain_cert_t *leaf,
                    const chain_cert_t *ca)
{
    for (unsigned i = 0; i < 2; ++i) {
        uint8_t seed[32] = {(uint8_t)(i + loss)};
        wire_init(&wires[i], MACS[i]);
        ip_init(&stacks[i], seed, now);
        ip_attach(&stacks[i], &wires[i].link);
        ip_configure(&stacks[i], &wires[i].link, ADDRESS[i], 0xffffff00, 0);
    }
    /* The server: OpenSSL behind a listener on port 443. */
    SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
    REQUIRE(ctx && SSL_CTX_set_min_proto_version(ctx, TLS1_3_VERSION));
    REQUIRE(SSL_CTX_set_ciphersuites(ctx, "TLS_CHACHA20_POLY1305_SHA256"));
    REQUIRE(SSL_CTX_set1_groups_list(ctx, "X25519"));
    REQUIRE(SSL_CTX_use_certificate(ctx, leaf->cert) == 1);
    REQUIRE(SSL_CTX_use_PrivateKey(ctx, leaf->key) == 1);
    REQUIRE(SSL_CTX_add1_chain_cert(ctx, ca->cert));
    SSL *ssl = SSL_new(ctx);
    BIO *in = BIO_new(BIO_s_mem()), *out = BIO_new(BIO_s_mem());
    SSL_set_bio(ssl, in, out);
    SSL_set_accept_state(ssl);
    static uint8_t server_rx[4096], server_tx[4096], client_rx[3000], client_tx[2000];
    ip_tcp_t server, client;
    ip_tcp_t *pool[1] = {&server};
    ip_listen_t listener;
    ip_tcp_init(&server, server_rx, sizeof server_rx, server_tx, sizeof server_tx);
    REQUIRE(ip_tcp_listen(&stacks[1], &listener, NULL, 443, pool, 1) == IP_OK);

    /* The client: our TLS on our TCP. */
    static tls_client_t tls;
    static sink_t reply;
    reply.size = 0;
    ip_tcp_init(&client, client_rx, sizeof client_rx, client_tx, sizeof client_tx);
    REQUIRE(ip_tcp_connect(&stacks[0], &client, ADDRESS[1], 443) == IP_OK);
    uint8_t random[64], record[TLS_SEND];
    ip_random(&stacks[0], random, sizeof random);
    tls_peer_t peer = {.name = HOST, .now = (int64_t)time(NULL), .pins = (const uint8_t (*)[32])pin,
                       .pin_count = 1};
    REQUIRE(tls_begin(&tls, &peer, random));

    static const char request[] = "GET /big HTTP/1.0\r\nHost: tls.example.test\r\n\r\n";
    static uint8_t answer[ANSWER], heard[1024];
    for (unsigned i = 0; i < ANSWER; ++i)
        answer[i] = (uint8_t)(i * 31 + loss);
    size_t heard_size = 0, answered = 0;
    bool asked = false, shut = false, closed = false;
    static uint8_t pending[1 << 16];
    size_t pending_size = 0;
    unsigned rounds;
    for (rounds = 0; rounds < 400000; ++rounds) {
        now += 1 + (next_random() % 8 == 0) * 30;
        /* Client side, between input and output. */
        ip_input(&stacks[0], now);
        if (client.state != IP_TCP_CLOSED && !closed) {
            uint8_t *space;
            const uint8_t *data;
            size_t size = ip_tcp_peek(&client, &data);
            if (size) {
                int used = tls_read(&tls, data, size, collect, &reply);
                if (used < 0)
                    printf("tls_read failed in phase %d\n", tls.phase);
                REQUIRE(used >= 0);
                ip_tcp_consume(&client, used);
            }
            if (ip_tcp_space(&client, &space) >= TLS_SEND) {
                int n = tls_poll(&tls, record);
                REQUIRE(n >= 0);
                if (n) {
                    REQUIRE(ip_tcp_write(&client, record, n) == (size_t)n);
                } else if (tls.phase == TLS_ACTIVE && !asked) {
                    n = tls_write(&tls, (const uint8_t *)request, sizeof request - 1, record);
                    REQUIRE(n > 0 && ip_tcp_write(&client, record, n) == (size_t)n);
                    asked = true;
                } else if (tls.phase == TLS_DONE) {
                    n = tls_close(&tls, record);
                    REQUIRE(n > 0 && ip_tcp_write(&client, record, n) == (size_t)n);
                    ip_tcp_close(&client);
                    closed = true;
                }
            }
        }
        ip_output(&stacks[0], now);

        /* Server side: TCP into OpenSSL and back. */
        ip_input(&stacks[1], now);
        if (server.state >= IP_TCP_ESTABLISHED) {
            const uint8_t *data;
            size_t size = ip_tcp_peek(&server, &data);
            if (size) {
                REQUIRE(BIO_write(in, data, (int)size) == (int)size);
                ip_tcp_consume(&server, size);
            }
            if (!SSL_is_init_finished(ssl)) {
                SSL_do_handshake(ssl);
            } else {
                int n = SSL_read(ssl, heard + heard_size, (int)(sizeof heard - heard_size));
                if (n > 0)
                    heard_size += n;
                if (memmem(heard, heard_size, "\r\n\r\n", 4)) {
                    while (answered < ANSWER && BIO_ctrl_pending(out) < 8192) {
                        size_t piece = ANSWER - answered < 3000 ? ANSWER - answered : 3000;
                        REQUIRE(SSL_write(ssl, answer + answered, (int)piece) == (int)piece);
                        answered += piece;
                    }
                    if (answered == ANSWER && !shut) {
                        SSL_shutdown(ssl);
                        shut = true;
                    }
                }
            }
            int n;
            while (pending_size < sizeof pending &&
                   (n = BIO_read(out, pending + pending_size, (int)(sizeof pending - pending_size))) > 0)
                pending_size += n;
            size_t sent = ip_tcp_write(&server, pending, pending_size);
            memmove(pending, pending + sent, pending_size - sent);
            pending_size -= sent;
            if (shut && !pending_size && (ip_tcp_events(&server) & IP_TCP_EOF))
                ip_tcp_close(&server);
        }
        ip_output(&stacks[1], now);
        carry(&wires[0], &wires[1], loss);
        carry(&wires[1], &wires[0], loss);
        if (client.state == IP_TCP_CLOSED && server.state == IP_TCP_CLOSED)
            break;
    }
    if (reply.size != ANSWER || tls.phase != TLS_CLOSED)
        printf("loss %u: reply %zu, phase %d, states %u %u, errors %d %d, rounds %u\n", loss,
               reply.size, tls.phase, client.state, server.state, client.error, server.error,
               rounds);
    CHECK(heard_size == sizeof request - 1 && !memcmp(heard, request, heard_size));
    CHECK_EQ(reply.size, ANSWER);
    CHECK(!memcmp(reply.data, answer, ANSWER));
    CHECK_EQ(tls.phase, TLS_CLOSED);
    CHECK_EQ(client.error, IP_OK);
    CHECK_EQ(server.error, IP_OK);
    /* The server saw our close_notify. */
    char byte;
    CHECK(SSL_read(ssl, &byte, 1) <= 0 && SSL_get_error(ssl, 0) == SSL_ERROR_ZERO_RETURN);
    SSL_free(ssl);
    SSL_CTX_free(ctx);
}

int main(void)
{
    int64_t t = time(NULL);
    chain_spec_t authority = {
        .name = "SumiOS test CA", .basic = "critical,CA:TRUE,pathlen:0",
        .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
        .from = t - 30 * DAY, .until = t + 365 * DAY, .bits = 2048,
    };
    chain_spec_t service = {
        .name = HOST, .san = "DNS:tls.example.test", .basic = "critical,CA:FALSE",
        .usage = "critical,digitalSignature,keyEncipherment", .purpose = "serverAuth",
        .from = t - DAY, .until = t + 90 * DAY, .bits = 2048,
    };
    chain_cert_t ca, leaf;
    REQUIRE(chain_make(&ca, &authority, NULL) && chain_make(&leaf, &service, &ca));
    uint8_t pin[32];
    tls_hash(32, ca.der, ca.size, pin);
    session(0, pin, &leaf, &ca);
    session(5, pin, &leaf, &ca);
    session(15, pin, &leaf, &ca);
    chain_free(&ca);
    chain_free(&leaf);
    if (!test_failures)
        puts("TLS over the native TCP against OpenSSL passes");
    TEST_END();
}
