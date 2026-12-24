#include "vendor_tls.h"
#include "tls_chain.h"
#include "../svc/svc.h"
#include <openssl/ssl.h>
#include <stdlib.h>
#include <string.h>

enum { DAY = 86400 };
static struct {
    ip_tcp_t tcp;
    ip_listen_t listener;
    uint8_t rx[4096], tx[4096], out[1 << 16], request[1024];
    size_t out_size, request_size, answered;
    SSL_CTX *ctx;
    SSL *ssl;
    BIO *from, *to;
    bool shut;
} s;

static void fresh(void)
{
    SSL_free(s.ssl);
    s.ssl = SSL_new(s.ctx);
    s.from = BIO_new(BIO_s_mem());
    s.to = BIO_new(BIO_s_mem());
    SSL_set_bio(s.ssl, s.from, s.to);
    SSL_set_accept_state(s.ssl);
    s.out_size = s.request_size = s.answered = 0;
    s.shut = false;
}

void tls_server_begin(ip_stack_t *stack, const char *name, int64_t utc)
{
    static chain_cert_t ca, leaf;
    if (!s.ctx) {
        char san[64];
        snprintf(san, sizeof san, "DNS:%s", name);
        chain_spec_t authority = {
            .name = "SumiOS test CA", .basic = "critical,CA:TRUE,pathlen:0",
            .usage = "critical,digitalSignature,keyCertSign,cRLSign", .purpose = "serverAuth",
            .from = utc - 30 * DAY, .until = utc + 365 * DAY,
        };
        chain_spec_t service = {
            .name = name, .san = san, .basic = "critical,CA:FALSE", .usage = "critical,digitalSignature",
            .purpose = "serverAuth", .from = utc - DAY, .until = utc + 90 * DAY,
        };
        s.ctx = SSL_CTX_new(TLS_server_method());
        if (!chain_make(&ca, &authority, NULL) || !chain_make(&leaf, &service, &ca) || !s.ctx ||
            !SSL_CTX_set_min_proto_version(s.ctx, TLS1_3_VERSION) || SSL_CTX_use_certificate(s.ctx, leaf.cert) != 1 ||
            SSL_CTX_use_PrivateKey(s.ctx, leaf.key) != 1 || !SSL_CTX_add1_chain_cert(s.ctx, ca.cert))
            abort();
        svc_trust_test_ca(ca.der, ca.size);
    }
    fresh();
    static ip_tcp_t *const pool[1] = {&s.tcp};
    ip_tcp_init(&s.tcp, s.rx, sizeof s.rx, s.tx, sizeof s.tx);
    ip_tcp_listen(stack, &s.listener, NULL, 443, pool, 1);
}

static void answer(void)
{
    int n = SSL_read(s.ssl, s.request + s.request_size, (int)(sizeof s.request - s.request_size));
    if (n > 0)
        s.request_size += (size_t)n;
    if (s.shut || !memmem(s.request, s.request_size, "\r\n\r\n", 4))
        return;
    if (!s.answered) {
        char head[96];
        int size = snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Length: %u\r\n\r\n", TLS_BODY);
        SSL_write(s.ssl, head, size);
    }
    while (s.answered < TLS_BODY && BIO_ctrl_pending(s.to) < 8192) {
        uint8_t piece[2000];
        for (unsigned i = 0; i < sizeof piece; ++i)
            piece[i] = tls_server_body((unsigned)s.answered + i);
        SSL_write(s.ssl, piece, sizeof piece);
        s.answered += sizeof piece;
    }
    if (s.answered == TLS_BODY) {
        SSL_shutdown(s.ssl);
        s.shut = true;
    }
}

void tls_server_turn(void)
{
    if (!s.ctx)
        return;
    if (ip_tcp_state(&s.tcp) == IP_TCP_CLOSED) {
        ip_tcp_release(&s.tcp);
        if (s.request_size || s.out_size || SSL_in_before(s.ssl) == 0)
            fresh();
        return;
    }
    const uint8_t *data;
    size_t size = ip_tcp_peek(&s.tcp, &data);
    if (size) {
        BIO_write(s.from, data, (int)size);
        ip_tcp_consume(&s.tcp, size);
    }
    if (SSL_is_init_finished(s.ssl))
        answer();
    else
        SSL_do_handshake(s.ssl);
    int n;
    while (s.out_size < sizeof s.out && (n = BIO_read(s.to, s.out + s.out_size, (int)(sizeof s.out - s.out_size))) > 0)
        s.out_size += (size_t)n;
    size_t sent = ip_tcp_write(&s.tcp, s.out, s.out_size);
    memmove(s.out, s.out + sent, s.out_size - sent);
    s.out_size -= sent;
    if (!s.out_size && ip_tcp_events(&s.tcp) & IP_TCP_EOF)
        ip_tcp_close(&s.tcp);
}
