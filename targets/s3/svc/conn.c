/* TCP connections and TLS driven from a fiber. Every wait parks the
 * fiber, even when data is already there, so a long transfer still lets
 * the other tasks run once per piece. */
#include <string.h>
#include "svc.h"
#include "transport.h"
#include "../fiber.h"
#include "../vault.h"
#if S3_VENDOR_ON
#include "../vendor/log.h"
#endif

/* svc_conn_take and svc_conn_give are in room.c, with the pool. */

enum { CLOCK_TIME = 10000 }; /* ms to wait for the time, as the manager gives the time server */

typedef struct {
    int tcp, want;
} wait_t;

static bool ready(void *arg)
{
    const wait_t *w = arg;
    int status = svc_tcp_status(w->tcp);
    return status < 0 || (status & w->want);
}

static bool stopped(const svc_conn_t *c)
{
    return s3_fiber_cancelled() || (c->stop && c->stop());
}

/* 0 once the status has a wanted flag or an error. */
static int wait(svc_conn_t *c, int want)
{
    if (!s3_fiber_self())
        return SVC_FAILED;
    if (stopped(c))
        return SVC_STOPPED;
    uint32_t limit = c->timeout;
    if (c->limited) {
        uint32_t left = c->deadline - s3_fiber_now();
        if (!left || left > INT32_MAX)
            return SVC_TIMEOUT;
        if (left < limit)
            limit = left;
    }
    wait_t w = {c->tcp, want};
    if (s3_fiber_park(ready, &w, limit))
        return 0;
    return stopped(c) ? SVC_STOPPED : SVC_TIMEOUT;
}

static int send_all(svc_conn_t *c, const uint8_t *p, size_t n)
{
    while (n) {
        int sent = svc_tcp_send(c->tcp, p, n);
        if (sent < 0)
            return SVC_FAILED;
        if (!sent) {
            int e = wait(c, SVC_TCP_WRITABLE);
            if (e)
                return e;
            continue;
        }
        p += sent;
        n -= (size_t)sent;
    }
    return 0;
}

/* Refill rx from TCP. Bytes read, 0 after the peer's FIN, or an error. */
static int fill(svc_conn_t *c)
{
    for (;;) {
        int e = wait(c, SVC_TCP_READABLE);
        if (e)
            return e;
        int got = svc_tcp_recv(c->tcp, c->rx, sizeof c->rx);
        if (got > 0) {
            c->rx_at = 0;
            c->rx_size = (size_t)got;
            return got;
        }
        if (got == SVC_TCP_END)
            return 0;
        if (got < 0)
            return SVC_FAILED;
    }
}

/* The fiber's turn: whether it has worked yet, and since when. An app that
 * draws all the time leaves about 20 ms between two turns, so a single
 * budget in each would make a handshake last seconds. */
typedef struct {
    uint32_t from;
    bool worked;
} turn_t;

/* Sends what tls_poll has and runs its work, one budget at a time, with
 * the other tasks let in when the turn is over. 0 once it waits for input. */
static int pump(svc_conn_t *c, turn_t *turn)
{
    for (;;) {
        if (tls_busy(&c->tls)) {
            if (turn->worked && svc_count() - turn->from >= svc_turn()) {
                if (!s3_fiber_yield())
                    return SVC_STOPPED;
                turn->worked = false;
            }
            if (!turn->worked)
                *turn = (turn_t){svc_count(), true};
        }
        int n = tls_poll(&c->tls, c->out);
        if (n < 0)
            return SVC_FAILED;
        if (n) {
            int e = send_all(c, c->out, (size_t)n);
            if (e)
                return e;
            continue;
        }
        if (!tls_busy(&c->tls))
            return 0;
    }
}

static bool clocked(void *arg)
{
    (void)arg;
    return svc_utc() > 0;
}

/* The first join after a cold start brings the time a moment after the link,
 * and no certificate can be checked before. */
static int await_clock(svc_conn_t *c)
{
    if (clocked(NULL))
        return 0;
    if (!s3_fiber_self())
        return SVC_FAILED;
    if (stopped(c))
        return SVC_STOPPED;
    uint32_t limit = CLOCK_TIME;
    if (c->limited) {
        uint32_t left = c->deadline - s3_fiber_now();
        if (!left || left > INT32_MAX)
            return SVC_TIMEOUT;
        if (left < limit)
            limit = left;
    }
    if (s3_fiber_park(clocked, NULL, limit))
        return 0;
    return stopped(c) ? SVC_STOPPED : SVC_REFUSED;
}

static int handshake(svc_conn_t *c)
{
    int late = await_clock(c);
    if (late)
        return late;
    tls_peer_t peer = {.name = c->host};
    if (!svc_trust(&peer, c->identity))
        return SVC_REFUSED;
    uint8_t randomness[64];
    svc_random(randomness, sizeof randomness);
    bool begun = tls_begin(&c->tls, &peer, randomness);
    vault_wipe(randomness, sizeof randomness);
    vault_wipe(&peer, sizeof peer);
    if (!begun)
        return SVC_REFUSED;
    c->secure = true;
    turn_t turn = {0};
    for (;;) {
        int e = pump(c, &turn);
        if (e)
            return e;
        if (c->tls.phase == TLS_ACTIVE)
            return 0;
        if (c->tls.phase != TLS_HANDSHAKE)
            return SVC_FAILED;
        if (c->rx_at == c->rx_size) {
            int got = fill(c);
            if (got <= 0)
                return got ? got : SVC_FAILED;
            turn.worked = false; /* It has parked. */
        }
        int used = tls_read(&c->tls, c->rx + c->rx_at, c->rx_size - c->rx_at, NULL, NULL);
        if (used < 0)
            return SVC_FAILED;
        c->rx_at += (size_t)used;
    }
}

#if S3_VENDOR_ON
static int open_steps(svc_conn_t *c, const char *host, uint16_t port, bool tls)
#else
int svc_conn_open(svc_conn_t *c, const char *host, uint16_t port, bool tls)
#endif
{
    size_t n = strlen(host);
    if (c->tcp >= 0 || !n || n > SVC_HOST_MAX)
        return SVC_REFUSED;
    for (size_t i = 0; i <= n; ++i)
        c->host[i] = host[i] >= 'A' && host[i] <= 'Z' ? (char)(host[i] + 32) : host[i];
    c->rx_at = c->rx_size = 0;
    c->plain_size = 0;
    c->ended = false;
    /* Before the server starts to wait for the handshake. */
    int late = tls ? await_clock(c) : 0;
    if (late)
        return late;
    c->tcp = svc_tcp_open(c->host, port);
    if (c->tcp < 0) {
        int e = c->tcp == SVC_TCP_NO_ROOM ? SVC_NO_ROOM : SVC_FAILED;
        c->tcp = -1;
        return e;
    }
    int e = wait(c, SVC_TCP_CONNECTED);
    if (e)
        return e;
    int status = svc_tcp_status(c->tcp);
    if (status < 0 || !(status & SVC_TCP_CONNECTED))
        return SVC_FAILED;
    return tls ? handshake(c) : 0;
}

#if S3_VENDOR_ON
/* With a word for the log, in numbers alone: how far it came, how it ended,
 * and how long that took. */
int svc_conn_open(svc_conn_t *c, const char *host, uint16_t port, bool tls)
{
    enum { NOT_ASKED = 1, CONNECTING, SECURING, OURS = 10 };
    uint32_t from = s3_fiber_now();
    int e = open_steps(c, host, port, tls), status = c->tcp < 0 ? 0 : svc_tcp_status(c->tcp);
    int step = c->tcp < 0 ? NOT_ASKED : c->secure ? SECURING : CONNECTING;
    /* What the stack says is more exact: no such name, or refused. */
    int how = e == SVC_FAILED && status < 0 ? status : e ? e - OURS : 0;
    uint32_t now = s3_fiber_now();
    vl_add(now, VL_SERVER, step, how, (int32_t)(now - from));
    return e;
}
#endif

int svc_conn_secure(svc_conn_t *c)
{
    if (c->tcp < 0 || c->secure || c->rx_at != c->rx_size)
        return SVC_FAILED;
    return handshake(c);
}

/* Keeps a pointer into the record buffer. The bytes stay valid until the
 * next tls_read, which only happens after they have all been returned. */
static bool take(void *context, const uint8_t *data, size_t size)
{
    svc_conn_t *c = context;
    c->plain = data;
    c->plain_size = size;
    return true;
}

static size_t give(void *to, const uint8_t **from, size_t *have, size_t want)
{
    size_t n = *have < want ? *have : want;
    memcpy(to, *from, n);
    *from += n;
    *have -= n;
    return n;
}

int svc_conn_read(svc_conn_t *c, void *data, size_t size)
{
    if (c->tcp < 0)
        return SVC_FAILED;
    if (!size)
        return 0;
    if (size > INT32_MAX)
        size = INT32_MAX;
    if (!c->secure) {
        if (c->rx_at == c->rx_size) {
            if (c->ended)
                return 0;
            int got = fill(c);
            if (got <= 0) {
                c->ended = !got;
                return got;
            }
        }
        const uint8_t *from = c->rx + c->rx_at;
        size_t have = c->rx_size - c->rx_at;
        size_t n = give(data, &from, &have, size);
        c->rx_at += n;
        return (int)n;
    }
    turn_t turn = {0};
    for (;;) {
        if (c->plain_size)
            return (int)give(data, &c->plain, &c->plain_size, size);
        /* A KeyUpdate may want an answer before the next record. */
        int e = pump(c, &turn);
        if (e)
            return e;
        if (c->tls.phase == TLS_DONE)
            return 0;
        if (c->tls.phase != TLS_ACTIVE)
            return SVC_FAILED;
        if (c->rx_at == c->rx_size) {
            int got = fill(c);
            /* TCP ended without close_notify: the data may be cut short. */
            if (got <= 0)
                return got ? got : SVC_FAILED;
        }
        int used = tls_read(&c->tls, c->rx + c->rx_at, c->rx_size - c->rx_at, take, c);
        if (used < 0)
            return SVC_FAILED;
        c->rx_at += (size_t)used;
    }
}

bool svc_conn_ready(const svc_conn_t *c)
{
    if (c->tcp < 0 || c->plain_size || c->rx_at < c->rx_size || c->ended)
        return true;
    int status = svc_tcp_status(c->tcp);
    return status < 0 || (status & SVC_TCP_READABLE);
}

int svc_conn_write(svc_conn_t *c, const void *data, size_t size)
{
    if (c->tcp < 0)
        return SVC_FAILED;
    const uint8_t *p = data;
    if (!c->secure)
        return send_all(c, p, size);
    while (size) {
        size_t n = size < TLS_DATA ? size : TLS_DATA;
        int sealed = tls_write(&c->tls, p, n, c->out);
        if (sealed <= 0)
            return SVC_FAILED;
        int e = send_all(c, c->out, (size_t)sealed);
        if (e)
            return e;
        p += n;
        size -= n;
    }
    return 0;
}

void svc_conn_close(svc_conn_t *c)
{
    if (c->tcp >= 0 && c->secure) {
        int n = tls_close(&c->tls, c->out);
        if (n > 0) {
            /* Best effort, bounded, so a stalled peer cannot hold the close. */
            uint32_t timeout = c->timeout;
            bool limited = c->limited;
            c->timeout = timeout < 1000 ? timeout : 1000;
            c->limited = false;
            send_all(c, c->out, (size_t)n);
            c->timeout = timeout;
            c->limited = limited;
        }
    }
    tls_clear(&c->tls);
    if (c->tcp >= 0)
        svc_tcp_close(c->tcp);
    c->tcp = -1;
    c->secure = c->ended = false;
    c->plain = NULL;
    c->plain_size = c->rx_at = c->rx_size = 0;
    vault_wipe(c->rx, sizeof c->rx);
}
