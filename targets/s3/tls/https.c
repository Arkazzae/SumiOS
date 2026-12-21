/* HTTPS on the native TCP. Each step moves records between one ip_tcp_t
 * and one tls_server_t, and plain bytes between the server and the HTTP
 * handler. A record is only made when TCP has room for a whole one,
 * because a sealed record cannot be made again. Deadlines stay with the
 * caller, as in net/link.c. */
#include "https.h"

static bool room(const ip_tcp_t *t)
{
    return t->tx_size - t->tx_used >= TLS_SEND;
}

/* Sends what the server has ready and gives it one budget of work. False
 * once it failed; its alert is then queued and TCP is closing. */
static bool flush(https_t *h, ip_tcp_t *t, uint8_t *buffer)
{
    while (room(t)) {
        int n = tls_server_poll(&h->tls, buffer);
        if (n < 0) {
            ip_tcp_close(t);
            h->closing = true;
            return false;
        }
        if (!n)
            break;
        ip_tcp_write(t, buffer, (size_t)n);
    }
    return h->tls.phase != TLS_FAILED;
}

static void drop(https_t *h, ip_stack_t *ip, ip_tcp_t *t)
{
    tls_server_clear(&h->tls);
    ip_tcp_abort(ip, t);
    h->closing = true;
}

void https_step(https_t *h, ip_stack_t *ip, ip_tcp_t *t, const tls_identity_t *id, const https_handler_t *handler,
                void *context)
{
    if (t->state == IP_TCP_FREE || t->state == IP_TCP_SYN_RECEIVED)
        return;
    if (!h->open || h->generation != t->generation) {
        uint8_t random[64];
        handler->reset(context);
        handler->random(context, random, sizeof random);
        bool ok = tls_server_begin(&h->tls, id, random);
        vault_wipe(random, sizeof random);
        h->generation = t->generation;
        h->open = true;
        h->closing = false;
        if (!ok)
            drop(h, ip, t);
    }
    if (t->state == IP_TCP_CLOSED) {
        tls_server_clear(&h->tls);
        handler->reset(context);
        h->open = false;
        ip_tcp_release(t);
        return;
    }
    uint8_t buffer[TLS_SEND];
    if (h->closing || !flush(h, t, buffer))
        return;
    /* What TCP received, while the server takes it. */
    const uint8_t *data;
    size_t size;
    while (!tls_server_busy(&h->tls) && h->tls.phase < TLS_DONE && (size = ip_tcp_peek(t, &data))) {
        int used = tls_server_read(&h->tls, data, size, handler->input, context);
        if (used <= 0)
            break;
        ip_tcp_consume(t, (size_t)used);
    }
    if (!flush(h, t, buffer))
        return;
    /* The client's close_notify, or the whole answer sent: ours, then FIN. */
    if (h->tls.phase == TLS_DONE || (h->tls.phase == TLS_ACTIVE && !tls_server_busy(&h->tls) &&
                                     handler->finished(context))) {
        if (!room(t))
            return;
        int n = tls_server_close(&h->tls, buffer);
        if (n > 0)
            ip_tcp_write(t, buffer, (size_t)n);
        ip_tcp_close(t);
        h->closing = true;
        return;
    }
    /* One record of the answer, sealed in place after its header. */
    if (h->tls.phase == TLS_ACTIVE && room(t) && !tls_server_busy(&h->tls)) {
        int n = handler->output(context, buffer + 5, TLS_DATA);
        if (n > 0)
            n = tls_server_write(&h->tls, buffer + 5, (size_t)n, buffer);
        if (n < 0) {
            drop(h, ip, t);
            return;
        }
        if (n)
            ip_tcp_write(t, buffer, (size_t)n);
    }
    /* A client that stops sending before the handshake ends never will. */
    if ((ip_tcp_events(t) & IP_TCP_EOF) && h->tls.phase == TLS_HANDSHAKE && !tls_server_busy(&h->tls))
        drop(h, ip, t);
}
