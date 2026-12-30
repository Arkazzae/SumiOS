/* TCP from RFC 9293, with RFC 6298 retransmission timing, RFC 6528
 * initial sequence numbers, RFC 5681 congestion control without SACK,
 * RFC 5961 checks on RST, SYN and ACK, and RFC 1337 TIME-WAIT. Segments
 * that arrive out of order are dropped and answered with a duplicate
 * ACK. No window scaling, timestamps, SACK or urgent data. */
#include "internal.h"
#include "../boot/loader/sha256.h"

enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };
enum {
    ACK_NOW = 1,   /* Acknowledge in the next ip_output. */
    SHUTDOWN = 2,  /* FIN follows the queued bytes. */
    PEER_FIN = 4,
    DISCARD = 8,   /* Closed for reading: received bytes are dropped. */
    NODELAY = 16,
    TIMING = 32,   /* One segment's round trip is being measured. */
    TIMER = 64,    /* due holds a retransmission or probe time. */
    PERSIST = 128, /* due is the next zero-window probe. */
    PASSIVE = 256, /* Came from a listener. */
    SYN_AGAIN = 512,
};
enum {
    RTO_FIRST = 1000, RTO_MIN = 1000, RTO_MAX = 60000,
    SYN_TRIES = 5, DATA_TRIES = 8, PROBE_TRIES = 12,
    MSL2 = 60000,   /* Twice a 30 s maximum segment lifetime. */
    ORPHAN = 60000, /* FIN-WAIT-2 after ip_tcp_close. */
    DEFAULT_MSS = 536,
};

static bool synchronized(const ip_tcp_t *c)
{
    return c->state >= IP_TCP_ESTABLISHED;
}

static unsigned syn_unacked(const ip_tcp_t *c)
{
    return c->state == IP_TCP_SYN_SENT || c->state == IP_TCP_SYN_RECEIVED;
}

/* Sequence number of the first byte in tx. */
static uint32_t start(const ip_tcp_t *c)
{
    return c->una + syn_unacked(c);
}

static bool fin_acked(const ip_tcp_t *c)
{
    return (c->flags & SHUTDOWN) && !c->tx_used && !syn_unacked(c) && c->una == c->top &&
           c->state >= IP_TCP_FIN_WAIT_1 && c->state != IP_TCP_CLOSE_WAIT;
}

static unsigned min(unsigned a, unsigned b)
{
    return a < b ? a : b;
}

static void unlink_tcb(ip_stack_t *s, ip_tcp_t *c)
{
    for (ip_tcp_t **p = &s->tcp; *p; p = &(*p)->next) {
        if (*p == c) {
            *p = c->next;
            break;
        }
    }
    c->next = NULL;
}

static void finish(ip_stack_t *s, ip_tcp_t *c, int error)
{
    unlink_tcb(s, c);
    /* A handshake from a listener that never completed goes back quietly. */
    bool quiet = (c->flags & PASSIVE) && c->state == IP_TCP_SYN_RECEIVED;
    c->state = quiet ? IP_TCP_FREE : IP_TCP_CLOSED;
    c->error = quiet ? 0 : error;
    c->flags &= NODELAY;
    if (quiet)
        c->rx_used = c->tx_used = c->rx_at = c->tx_at = 0;
}

static unsigned count(const ip_stack_t *s)
{
    unsigned n = 0;
    for (const ip_tcp_t *c = s->tcp; c; c = c->next)
        ++n;
    return n;
}

static uint32_t isn(ip_stack_t *s, uint32_t local, uint32_t remote, unsigned lport, unsigned rport)
{
    uint8_t tuple[12], digest[32];
    put32(tuple, local);
    put32(tuple + 4, remote);
    put16(tuple + 8, lport);
    put16(tuple + 10, rport);
    s3_sha256_t h;
    s3_sha256_begin(&h);
    s3_sha256_add(&h, s->secret, sizeof s->secret);
    s3_sha256_add(&h, tuple, sizeof tuple);
    s3_sha256_end(&h, digest);
    /* RFC 6528: a keyed hash of the connection plus a 4 us clock. */
    return be32(digest) + s->now * 250u;
}

/* After ip_tcp_close nothing is stored, and the window stays that of the
 * empty buffer: a larger one would only invite more that nobody reads. */
static unsigned space_rx(const ip_tcp_t *c)
{
    return c->rx_size - c->rx_used;
}

/* Receiver silly window avoidance (RFC 9293 3.8.6.2.2): the right edge
 * moves only by at least min(half the buffer, one MSS). */
static unsigned window(ip_tcp_t *c, bool update)
{
    unsigned free = space_rx(c);
    unsigned current = before(c->rcv, c->adv) ? c->adv - c->rcv : 0;
    unsigned step = min(c->rx_size / 2, c->mss ? c->mss : IP_MSS);
    unsigned w = free >= current + step || free == c->rx_size ? free : min(current, free);
    if (w > 65535)
        w = 65535;
    if (update)
        c->adv = c->rcv + w;
    return w;
}

static bool wants_update(ip_tcp_t *c)
{
    if (!synchronized(c) || (c->flags & PEER_FIN))
        return false;
    unsigned free = space_rx(c), current = before(c->rcv, c->adv) ? c->adv - c->rcv : 0;
    return free > current && free - current >= min(c->rx_size / 2, 2 * c->mss);
}

static void copy_out(const ip_tcp_t *c, uint8_t *out, unsigned offset, unsigned size)
{
    unsigned at = (c->tx_at + offset) % c->tx_size;
    unsigned first = min(size, c->tx_size - at);
    memcpy(out, c->tx + at, first);
    memcpy(out + first, c->tx, size - first);
}

static bool raw_segment(ip_stack_t *s, ip_link_t *link, uint32_t local, uint32_t remote,
                        unsigned lport, unsigned rport, uint32_t seq, uint32_t ack,
                        unsigned flags, unsigned window)
{
    int error;
    uint8_t *f = ip_frame(s, &link, remote, &error);
    if (!f)
        return false;
    uint8_t *t = f + HEADERS;
    memset(t, 0, 20);
    put16(t, lport);
    put16(t + 2, rport);
    put32(t + 4, seq);
    put32(t + 8, ack);
    t[12] = 5 << 4;
    t[13] = flags;
    put16(t + 14, window);
    return ip_send(s, link, f, local, remote, PROTO_TCP, 20, 0);
}

static bool segment(ip_stack_t *s, ip_tcp_t *c, uint32_t seq, unsigned flags, unsigned offset,
                    unsigned size)
{
    ip_link_t *link = c->link;
    int error;
    uint8_t *f = ip_frame(s, &link, c->remote, &error);
    if (!f)
        return false;
    uint8_t *t = f + HEADERS;
    unsigned header = flags & SYN ? 24 : 20;
    memset(t, 0, header);
    put16(t, c->local_port);
    put16(t + 2, c->remote_port);
    put32(t + 4, seq);
    put32(t + 8, flags & ACK ? c->rcv : 0);
    t[12] = header / 4 << 4;
    t[13] = flags;
    put16(t + 14, flags & RST ? 0 : window(c, true));
    if (flags & SYN) {
        t[20] = 2;
        t[21] = 4;
        put16(t + 22, ip_link_mss(c->link));
    }
    if (size)
        copy_out(c, t + header, offset, size);
    if (!ip_send(s, link, f, c->local, c->remote, PROTO_TCP, header + size, 0))
        return false;
    if (flags & ACK)
        c->flags &= ~ACK_NOW;
    return true;
}

static void arm(ip_tcp_t *c, uint32_t now, uint32_t delay)
{
    c->due = now + delay;
    c->flags |= TIMER;
}

static void reset(ip_stack_t *s, ip_tcp_t *c, int error)
{
    if (synchronized(c) || c->state == IP_TCP_SYN_RECEIVED)
        segment(s, c, c->nxt, RST, 0, 0);
    finish(s, c, error);
}

static void enter_time_wait(ip_stack_t *s, ip_tcp_t *c, bool answer)
{
    ip_wait_t *w = &s->wait[0];
    for (unsigned i = 0; i < IP_TIME_WAIT; ++i) {
        ip_wait_t *v = &s->wait[i];
        if (!v->used) {
            w = v;
            break;
        }
        if (before(v->expires, w->expires))
            w = v;
    }
    *w = (ip_wait_t){c->local, c->remote, c->nxt, c->rcv, s->now + MSL2, c->local_port,
                     c->remote_port, (uint8_t)ip_index(s, c->link), 1};
    /* The last ACK leaves now. A repeated FIN gets the next one. */
    if (answer)
        raw_segment(s, c->link, c->local, c->remote, c->local_port, c->remote_port, c->nxt,
                    c->rcv, ACK, 0);
    finish(s, c, IP_OK);
}

/* RFC 6298 */
static void sample(ip_tcp_t *c, uint32_t r)
{
    if (!r)
        r = 1;
    if (!c->srtt) {
        c->srtt = r << 3;
        c->rttvar = r << 1;
    } else {
        int32_t delta = (int32_t)r - (int32_t)(c->srtt >> 3);
        c->srtt += delta;
        if (!c->srtt)
            c->srtt = 1;
        if (delta < 0)
            delta = -delta;
        c->rttvar += delta - (int32_t)(c->rttvar >> 2);
    }
    uint32_t variance = c->rttvar ? c->rttvar : 1; /* 4 * RTTVAR, at least G = 1 ms */
    uint32_t rto = (c->srtt >> 3) + variance;
    c->rto = rto < RTO_MIN ? RTO_MIN : rto > RTO_MAX ? RTO_MAX : rto;
}

static void restart(ip_tcp_t *c, uint32_t now, unsigned mss)
{
    c->una = c->nxt = c->top = c->iss;
    c->rto = RTO_FIRST;
    c->ssthresh = 65535;
    c->cwnd = mss > 2190 ? 2 * mss : mss > 1095 ? 3 * mss : 4 * mss;
    c->last = now;
    c->flags &= NODELAY | PASSIVE;
    c->srtt = c->rttvar = c->retries = c->duplicates = 0;
    c->error = 0;
    ++c->generation;
}

static unsigned option_mss(const ip_link_t *link, const uint8_t *p, unsigned header)
{
    unsigned mss = DEFAULT_MSS;
    for (unsigned i = 20; i < header;) {
        if (p[i] == 0)
            break;
        if (p[i] == 1) {
            ++i;
            continue;
        }
        if (i + 1 >= header || p[i + 1] < 2 || p[i + 1] > header - i)
            break;
        if (p[i] == 2 && p[i + 1] == 4 && be16(p + i + 2))
            mss = be16(p + i + 2);
        i += p[i + 1];
    }
    unsigned most = ip_link_mss(link);
    return mss < 64 ? 64 : mss > most ? most : mss;
}

static bool tuple_busy(const ip_stack_t *s, uint32_t remote, unsigned rport, unsigned lport)
{
    for (const ip_tcp_t *c = s->tcp; c; c = c->next)
        if (c->local_port == lport && c->remote == remote && c->remote_port == rport)
            return true;
    for (unsigned i = 0; i < IP_TIME_WAIT; ++i) {
        const ip_wait_t *w = &s->wait[i];
        if (w->used && w->local_port == lport && w->remote == remote && w->remote_port == rport)
            return true;
    }
    for (const ip_listen_t *l = s->listeners; l; l = l->next)
        if (l->port == lport)
            return true;
    return false;
}

void ip_tcp_init(ip_tcp_t *c, void *rx, size_t rx_size, void *tx, size_t tx_size)
{
    memset(c, 0, sizeof *c);
    c->rx = rx;
    c->tx = tx;
    c->rx_size = rx_size > 65535 ? 65535 : rx_size;
    c->tx_size = tx_size > 65535 ? 65535 : tx_size;
}

int ip_tcp_connect(ip_stack_t *s, ip_tcp_t *c, uint32_t address, uint16_t port)
{
    if ((c->state != IP_TCP_FREE && c->state != IP_TCP_CLOSED) || !c->rx_size || !c->tx_size ||
        !port || !address)
        return IP_EINVAL;
    if (count(s) >= IP_TCP_MAX)
        return IP_EFULL;
    ip_link_t *link = NULL;
    int error;
    /* Only the route is wanted. ARP starts resolving the next hop now. */
    uint8_t *f = ip_frame(s, &link, address, &error);
    (void)f;
    if (!link || !link->address || address == IP_BROADCAST || (address >> 28) == 14)
        return IP_EUNREACH;
    uint16_t local = 0;
    for (unsigned tries = 0; !local; ++tries) {
        uint16_t r;
        ip_random(s, &r, sizeof r);
        r |= 0xc000;
        if (!tuple_busy(s, address, port, r))
            local = r;
        else if (tries > 64)
            return IP_EINUSE;
    }
    uint16_t generation = c->generation;
    ip_tcp_init(c, c->rx, c->rx_size, c->tx, c->tx_size);
    c->generation = generation;
    c->link = link;
    c->local = link->address;
    c->remote = address;
    c->local_port = local;
    c->remote_port = port;
    c->iss = isn(s, c->local, address, local, port);
    c->mss = (uint16_t)ip_link_mss(link);
    restart(c, s->now, c->mss);
    c->state = IP_TCP_SYN_SENT;
    c->next = s->tcp;
    s->tcp = c;
    return IP_OK;
}

int ip_tcp_listen(ip_stack_t *s, ip_listen_t *l, ip_link_t *link, uint16_t port,
                  ip_tcp_t *const *pool, unsigned count)
{
    if (!port || !count)
        return IP_EINVAL;
    for (const ip_listen_t *o = s->listeners; o; o = o->next)
        if (o->port == port)
            return IP_EINUSE;
    *l = (ip_listen_t){.next = s->listeners, .link = link, .pool = pool, .count = count, .port = port};
    s->listeners = l;
    return IP_OK;
}

void ip_tcp_unlisten(ip_stack_t *s, ip_listen_t *l)
{
    for (ip_listen_t **p = &s->listeners; *p; p = &(*p)->next) {
        if (*p == l) {
            *p = l->next;
            break;
        }
    }
    l->next = NULL;
}

size_t ip_tcp_peek(const ip_tcp_t *c, const uint8_t **data)
{
    *data = c->rx + c->rx_at;
    return min(c->rx_used, c->rx_size - c->rx_at);
}

void ip_tcp_consume(ip_tcp_t *c, size_t size)
{
    if (size > c->rx_used)
        size = c->rx_used;
    c->rx_at = (c->rx_at + size) % c->rx_size;
    c->rx_used -= size;
    if (!c->rx_used)
        c->rx_at = 0;
}

size_t ip_tcp_read(ip_tcp_t *c, void *out, size_t size)
{
    uint8_t *p = out;
    size_t done = 0;
    while (done < size) {
        const uint8_t *data;
        size_t n = ip_tcp_peek(c, &data);
        if (!n)
            break;
        if (n > size - done)
            n = size - done;
        memcpy(p + done, data, n);
        ip_tcp_consume(c, n);
        done += n;
    }
    return done;
}

static bool writable(const ip_tcp_t *c)
{
    return !(c->flags & SHUTDOWN) &&
           (c->state == IP_TCP_SYN_SENT || c->state == IP_TCP_SYN_RECEIVED ||
            c->state == IP_TCP_ESTABLISHED || c->state == IP_TCP_CLOSE_WAIT);
}

size_t ip_tcp_space(ip_tcp_t *c, uint8_t **space)
{
    *space = NULL;
    if (!writable(c) || !c->tx_size)
        return 0;
    if (!c->tx_used)
        c->tx_at = 0;
    unsigned free = c->tx_size - c->tx_used;
    unsigned pos = (c->tx_at + c->tx_used) % c->tx_size;
    unsigned run = pos >= c->tx_at ? c->tx_size - pos : c->tx_at - pos;
    *space = c->tx + pos;
    return min(run, free);
}

void ip_tcp_commit(ip_tcp_t *c, size_t size)
{
    if (writable(c))
        c->tx_used += min(size, c->tx_size - c->tx_used);
}

size_t ip_tcp_write(ip_tcp_t *c, const void *data, size_t size)
{
    const uint8_t *p = data;
    size_t done = 0;
    while (done < size) {
        uint8_t *space;
        size_t n = ip_tcp_space(c, &space);
        if (!n)
            break;
        if (n > size - done)
            n = size - done;
        memcpy(space, p + done, n);
        ip_tcp_commit(c, n);
        done += n;
    }
    return done;
}

void ip_tcp_shutdown(ip_tcp_t *c)
{
    if (c->state >= IP_TCP_SYN_SENT)
        c->flags |= SHUTDOWN;
}

void ip_tcp_close(ip_tcp_t *c)
{
    ip_tcp_shutdown(c);
    if (c->state >= IP_TCP_SYN_SENT) {
        c->flags |= DISCARD;
        c->rx_used = c->rx_at = 0;
    }
}

bool ip_tcp_leave(ip_stack_t *s, ip_tcp_t *c)
{
    if (c->state != IP_TCP_FIN_WAIT_2)
        return false;
    ++c->rcv; /* The peer's FIN, still to come. */
    enter_time_wait(s, c, false);
    return true;
}

void ip_tcp_abort(ip_stack_t *s, ip_tcp_t *c)
{
    if (c->state >= IP_TCP_SYN_SENT) {
        c->flags &= ~PASSIVE;
        reset(s, c, IP_EABORTED);
    }
}

void ip_tcp_release(ip_tcp_t *c)
{
    if (c->state == IP_TCP_CLOSED) {
        c->state = IP_TCP_FREE;
        c->error = 0;
        c->rx_used = c->tx_used = c->rx_at = c->tx_at = 0;
        c->flags &= NODELAY;
    }
}

void ip_tcp_deadline(ip_tcp_t *c, uint32_t at)
{
    c->deadline = at ? at : 0;
}

void ip_tcp_nodelay(ip_tcp_t *c, bool on)
{
    c->flags = on ? c->flags | NODELAY : c->flags & ~NODELAY;
}

unsigned ip_tcp_events(const ip_tcp_t *c)
{
    unsigned e = 0;
    if (c->rx_used)
        e |= IP_TCP_READABLE;
    if (writable(c) && c->tx_used < c->tx_size && c->state >= IP_TCP_ESTABLISHED)
        e |= IP_TCP_WRITABLE;
    if ((c->flags & PEER_FIN || c->state == IP_TCP_CLOSED) && !c->rx_used)
        e |= IP_TCP_EOF;
    if (c->state == IP_TCP_CLOSED)
        e |= IP_TCP_DONE;
    return e;
}

/* Send what the window, the congestion window and Nagle allow. */
static void transmit(ip_stack_t *s, ip_tcp_t *c)
{
    if (syn_unacked(c)) {
        if (c->nxt == c->iss) {
            c->nxt = c->top = c->iss + 1;
            c->flags |= SYN_AGAIN | TIMING;
            c->rtt_seq = c->nxt;
            c->rtt_start = s->now;
            arm(c, s->now, c->rto);
        }
        unsigned flags = c->state == IP_TCP_SYN_SENT ? SYN : SYN | ACK;
        if ((c->flags & SYN_AGAIN) && segment(s, c, c->iss, flags, 0, 0))
            c->flags &= ~SYN_AGAIN;
        return;
    }
    for (unsigned budget = 0; budget < 8; ++budget) {
        uint32_t first = start(c);
        unsigned sent = c->nxt - first, unsent = sent < c->tx_used ? c->tx_used - sent : 0;
        unsigned flight = c->nxt - c->una;
        unsigned limit = min(c->window, c->cwnd);
        unsigned usable = limit > flight ? limit - flight : 0;
        unsigned size = min(min(unsent, usable), c->mss);
        bool fin_out = sent > c->tx_used;
        bool fin = (c->flags & SHUTDOWN) && !fin_out && size == unsent &&
                   (c->state == IP_TCP_ESTABLISHED || c->state == IP_TCP_CLOSE_WAIT ||
                    c->state == IP_TCP_FIN_WAIT_1 || c->state == IP_TCP_CLOSING ||
                    c->state == IP_TCP_LAST_ACK);
        /* Nagle: hold a small segment while data is in flight. */
        if (size && size < c->mss && size == unsent && flight && !(c->flags & NODELAY) && !fin)
            size = 0;
        if (!size && !fin) {
            if (c->flags & ACK_NOW || wants_update(c))
                segment(s, c, c->nxt, ACK, 0, 0);
            if (unsent && !c->window && !flight && !(c->flags & TIMER)) {
                c->flags |= PERSIST;
                c->duplicates = 0;
                arm(c, s->now, c->rto);
            }
            return;
        }
        unsigned flags = ACK | (size && size == unsent ? PSH : 0) | (fin ? FIN : 0);
        if (!segment(s, c, c->nxt, flags, sent, size)) {
            if (!(c->flags & TIMER))
                arm(c, s->now, c->rto); /* Retries count while ARP fails. */
            return;
        }
        bool fresh = !before(c->nxt, c->top);
        c->nxt += size + fin;
        if (before(c->top, c->nxt))
            c->top = c->nxt;
        if (fin && c->state == IP_TCP_ESTABLISHED)
            c->state = IP_TCP_FIN_WAIT_1;
        else if (fin && c->state == IP_TCP_CLOSE_WAIT)
            c->state = IP_TCP_LAST_ACK;
        if (fresh && !(c->flags & TIMING)) {
            c->flags |= TIMING;
            c->rtt_seq = c->nxt;
            c->rtt_start = s->now;
        }
        if (!(c->flags & TIMER) || (c->flags & PERSIST)) {
            c->flags &= ~PERSIST;
            arm(c, s->now, c->rto);
        }
    }
}

static void timeout(ip_stack_t *s, ip_tcp_t *c)
{
    c->flags &= ~TIMER;
    if (c->flags & PERSIST) {
        if (++c->retries > PROBE_TRIES) {
            reset(s, c, IP_ETIMEDOUT);
            return;
        }
        /* RFC 9293 3.8.6.1: an old sequence number draws an ACK with
         * the current window, without putting data beyond it. */
        segment(s, c, c->una - 1, ACK, 0, 0);
        /* duplicates counts probes for the backoff while nothing is in
         * flight. retries only counts probes nobody answered. */
        if (c->duplicates < 6)
            ++c->duplicates;
        uint32_t wait = c->rto << c->duplicates;
        arm(c, s->now, wait > RTO_MAX ? RTO_MAX : wait);
        return;
    }
    bool waiting = c->tx_used || ((c->flags & SHUTDOWN) && !fin_acked(c));
    if (c->top == c->una && !syn_unacked(c) && !waiting)
        return;
    if (++c->retries > (syn_unacked(c) ? SYN_TRIES : DATA_TRIES)) {
        reset(s, c, IP_ETIMEDOUT);
        return;
    }
    unsigned flight = c->top - c->una;
    c->ssthresh = flight / 2 > 2u * c->mss ? flight / 2 : 2u * c->mss;
    c->cwnd = c->mss;
    c->rto = c->rto * 2 > RTO_MAX ? RTO_MAX : c->rto * 2;
    c->flags &= ~TIMING; /* Karn: no samples from repeated segments. */
    c->duplicates = 0;
    if (syn_unacked(c))
        c->flags |= SYN_AGAIN;
    else
        c->nxt = c->una; /* Go back and resend from the oldest byte. */
    arm(c, s->now, c->rto);
}

static void timers(ip_stack_t *s, ip_tcp_t *c)
{
    if (c->deadline && due(s->now, c->deadline)) {
        reset(s, c, IP_ETIMEDOUT);
        return;
    }
    if (c->state == IP_TCP_FIN_WAIT_2 && (c->flags & DISCARD) && due(s->now, c->last + ORPHAN)) {
        finish(s, c, IP_ETIMEDOUT);
        return;
    }
    if ((c->flags & TIMER) && due(s->now, c->due))
        timeout(s, c);
}

void tcp_output(ip_stack_t *s)
{
    for (unsigned i = 0; i < IP_TIME_WAIT; ++i)
        if (s->wait[i].used && due(s->now, s->wait[i].expires))
            s->wait[i].used = 0;
    for (ip_tcp_t *c = s->tcp, *next; c; c = next) {
        next = c->next;
        timers(s, c);
        if (c->state >= IP_TCP_SYN_SENT)
            transmit(s, c);
    }
}

uint32_t tcp_wait(const ip_stack_t *s, uint32_t now)
{
    uint32_t wait = UINT32_MAX;
    for (const ip_tcp_t *c = s->tcp; c; c = c->next) {
        uint32_t times[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
        if (c->flags & ACK_NOW || c->flags & SYN_AGAIN)
            return 0;
        if (c->flags & TIMER)
            times[0] = due(now, c->due) ? 0 : c->due - now;
        if (c->deadline)
            times[1] = due(now, c->deadline) ? 0 : c->deadline - now;
        if (c->state == IP_TCP_FIN_WAIT_2 && (c->flags & DISCARD))
            times[2] = due(now, c->last + ORPHAN) ? 0 : c->last + ORPHAN - now;
        for (unsigned i = 0; i < 3; ++i)
            if (times[i] < wait)
                wait = times[i];
    }
    return wait;
}

void tcp_moved(ip_stack_t *s, ip_link_t *link, uint32_t address)
{
    for (ip_tcp_t *c = s->tcp, *next; c; c = next) {
        next = c->next;
        if (c->link == link && c->local == address) {
            c->flags &= ~PASSIVE;
            finish(s, c, IP_EABORTED);
        }
    }
    for (unsigned i = 0; i < IP_TIME_WAIT; ++i)
        if (s->wait[i].local == address)
            s->wait[i].used = 0;
}

void tcp_clear(ip_stack_t *s)
{
    while (s->tcp) {
        s->tcp->flags &= ~PASSIVE;
        finish(s, s->tcp, IP_EABORTED);
    }
}

/* A segment for no connection: RFC 9293 3.10.7.1. */
static void refuse(ip_stack_t *s, ip_link_t *link, uint32_t local, uint32_t remote,
                   const uint8_t *p, unsigned size, unsigned header)
{
    unsigned flags = p[13];
    if (flags & RST)
        return;
    if (flags & ACK) {
        raw_segment(s, link, local, remote, be16(p + 2), be16(p), be32(p + 8), 0, RST, 0);
    } else {
        uint32_t length = size - header + !!(flags & SYN) + !!(flags & FIN);
        raw_segment(s, link, local, remote, be16(p + 2), be16(p), 0, be32(p + 4) + length,
                    RST | ACK, 0);
    }
}

static void accept(ip_stack_t *s, ip_listen_t *l, ip_link_t *link, uint32_t local, uint32_t remote,
                   const uint8_t *p, unsigned header)
{
    ip_tcp_t *c = NULL;
    for (unsigned i = 0; i < l->count && !c; ++i)
        if (l->pool[i]->state == IP_TCP_FREE && l->pool[i]->rx_size && l->pool[i]->tx_size)
            c = l->pool[i];
    if (!c || count(s) >= IP_TCP_MAX)
        return; /* The peer retries its SYN. */
    c->link = link;
    c->local = local;
    c->remote = remote;
    c->local_port = l->port;
    c->remote_port = be16(p);
    c->iss = isn(s, local, remote, l->port, c->remote_port);
    c->mss = option_mss(link, p, header);
    c->flags = (c->flags & NODELAY) | PASSIVE;
    restart(c, s->now, c->mss);
    c->rx_used = c->tx_used = c->rx_at = c->tx_at = 0;
    c->deadline = 0;
    c->rcv = be32(p + 4) + 1;
    c->adv = c->rcv;
    c->window = be16(p + 14);
    c->wl1 = be32(p + 4);
    c->wl2 = c->iss;
    c->state = IP_TCP_SYN_RECEIVED;
    c->next = s->tcp;
    s->tcp = c;
}

static void listen_input(ip_stack_t *s, ip_link_t *link, uint32_t local, uint32_t remote,
                         const uint8_t *p, unsigned size, unsigned header)
{
    unsigned port = be16(p + 2), flags = p[13];
    ip_listen_t *l = s->listeners;
    while (l && (l->port != port || (l->link && l->link != link)))
        l = l->next;
    if (!l) {
        refuse(s, link, local, remote, p, size, header);
        return;
    }
    if (l->near && !ip_near(link, remote))
        return;
    if (flags & RST)
        return;
    if (flags & ACK) {
        refuse(s, link, local, remote, p, size, header);
        return;
    }
    if ((flags & (SYN | FIN)) == SYN)
        accept(s, l, link, local, remote, p, header);
}

static void wait_input(ip_stack_t *s, ip_wait_t *w, ip_link_t *link, const uint8_t *p,
                       unsigned size, unsigned header)
{
    unsigned flags = p[13];
    uint32_t seq = be32(p + 4);
    if (flags & RST)
        return; /* RFC 1337 */
    if ((flags & (SYN | ACK)) == SYN && before(w->receive, seq)) {
        /* RFC 9293 3.10.7.4 allows a new connection from TIME-WAIT. */
        uint32_t local = w->local, remote = w->remote;
        w->used = 0;
        listen_input(s, link, local, remote, p, size, header);
        return;
    }
    if ((flags & FIN) || size > header || (flags & SYN)) {
        if (flags & FIN)
            w->expires = s->now + MSL2;
        raw_segment(s, link, w->local, w->remote, w->local_port, w->remote_port, w->send,
                    w->receive, ACK, 0);
    }
}

/* The SYN is acknowledged. RFC 6298 5.7: after a repeated SYN without
 * a sample, data starts with a 3 s timeout. */
static void synchronize(ip_stack_t *s, ip_tcp_t *c, uint32_t seq, uint32_t ack, unsigned wnd)
{
    if ((c->flags & TIMING) && !before(ack, c->rtt_seq))
        sample(c, s->now - c->rtt_start);
    else if (c->retries && !c->srtt && c->rto < 3000)
        c->rto = 3000;
    c->flags &= ~(TIMING | TIMER | SYN_AGAIN);
    c->retries = 0;
    c->state = IP_TCP_ESTABLISHED;
    c->una = ack;
    if (before(c->nxt, ack))
        c->nxt = ack;
    c->window = wnd;
    c->wl1 = seq;
    c->wl2 = ack;
}

static void syn_sent(ip_stack_t *s, ip_tcp_t *c, const uint8_t *p, unsigned header)
{
    unsigned flags = p[13];
    uint32_t seq = be32(p + 4), ack = be32(p + 8);
    bool acceptable = (flags & ACK) && before(c->iss, ack) && !before(c->top, ack);
    if ((flags & ACK) && !acceptable) {
        if (!(flags & RST))
            raw_segment(s, c->link, c->local, c->remote, c->local_port, c->remote_port, ack, 0,
                        RST, 0);
        return;
    }
    if (flags & RST) {
        if (acceptable)
            finish(s, c, IP_EREFUSED);
        return;
    }
    if (!(flags & SYN))
        return;
    c->rcv = seq + 1;
    c->adv = c->rcv;
    c->mss = option_mss(c->link, p, header);
    c->cwnd = c->mss > 2190 ? 2 * c->mss : c->mss > 1095 ? 3 * c->mss : 4 * c->mss;
    c->window = be16(p + 14);
    c->wl1 = seq;
    c->wl2 = ack;
    c->last = s->now;
    if (flags & ACK) {
        synchronize(s, c, seq, ack, be16(p + 14));
        c->flags |= ACK_NOW;
    } else {
        /* Simultaneous open. */
        c->state = IP_TCP_SYN_RECEIVED;
        c->flags |= SYN_AGAIN;
    }
}

static void challenge(ip_tcp_t *c)
{
    c->flags |= ACK_NOW;
}

/* False when the segment must be dropped. */
static bool acknowledge(ip_stack_t *s, ip_tcp_t *c, uint32_t seq, uint32_t ack, unsigned wnd,
                        bool pure)
{
    if (before(c->top, ack)) {
        challenge(c); /* Acknowledges data never sent. */
        return false;
    }
    if (before(ack, c->una - 65535)) {
        challenge(c); /* RFC 5961 5.2: far too old. */
        return false;
    }
    if (before(c->una, ack)) {
        uint32_t acked = ack - c->una;
        if (syn_unacked(c))
            --acked;
        unsigned data = min(acked, c->tx_used);
        c->tx_at = c->tx_used == data ? 0 : (c->tx_at + data) % c->tx_size;
        c->tx_used -= data;
        c->una = ack;
        if (before(c->nxt, ack))
            c->nxt = ack;
        if ((c->flags & TIMING) && !before(ack, c->rtt_seq)) {
            sample(c, s->now - c->rtt_start);
            c->flags &= ~TIMING;
        }
        /* RFC 5681 slow start and congestion avoidance. */
        if (c->cwnd < c->ssthresh) {
            c->cwnd += min(acked, c->mss);
        } else {
            uint32_t grow = c->mss * c->mss / c->cwnd;
            c->cwnd += grow ? grow : 1;
        }
        if (c->cwnd > 1u << 20)
            c->cwnd = 1u << 20;
        c->retries = 0;
        c->duplicates = 0;
        c->flags &= ~(TIMER | PERSIST);
        if (c->una != c->top)
            arm(c, s->now, c->rto);
    } else if (ack == c->una && pure && wnd == c->window && c->top != c->una) {
        if (++c->duplicates == 3) {
            /* Fast retransmit of the oldest segment (RFC 5681 3.2). */
            unsigned flight = c->top - c->una;
            c->ssthresh = flight / 2 > 2u * c->mss ? flight / 2 : 2u * c->mss;
            c->cwnd = c->ssthresh;
            c->flags &= ~TIMING;
            unsigned size = min(c->tx_used, c->mss);
            bool fin = (c->flags & SHUTDOWN) && size == c->tx_used && c->top == c->una + size + 1;
            segment(s, c, c->una, ACK | (fin ? FIN : 0), 0, size);
        }
    }
    if (before(c->wl1, seq) || (c->wl1 == seq && !before(ack, c->wl2))) {
        c->window = wnd;
        c->wl1 = seq;
        c->wl2 = ack;
    }
    if (c->flags & PERSIST) {
        c->retries = 0; /* The peer answers its probes. */
        if (c->window) {
            c->flags &= ~(PERSIST | TIMER);
            c->duplicates = 0;
            c->nxt = c->una;
        }
    }
    return true;
}

static void deliver(ip_tcp_t *c, const uint8_t *data, unsigned size)
{
    if (c->flags & DISCARD) {
        c->rcv += size;
        return;
    }
    unsigned at = (c->rx_at + c->rx_used) % c->rx_size;
    unsigned first = min(size, c->rx_size - at);
    memcpy(c->rx + at, data, first);
    memcpy(c->rx, data + first, size - first);
    c->rx_used += size;
    c->rcv += size;
}

static void established(ip_stack_t *s, ip_tcp_t *c, const uint8_t *p, unsigned size,
                        unsigned header)
{
    unsigned flags = p[13];
    uint32_t seq = be32(p + 4), ack = be32(p + 8);
    const uint8_t *data = p + header;
    unsigned length = size - header;
    unsigned space = space_rx(c);
    if (space > 65535)
        space = 65535;

    if (c->state == IP_TCP_SYN_RECEIVED && (flags & (SYN | ACK | RST)) == SYN &&
        seq + 1 == c->rcv) {
        c->flags |= SYN_AGAIN; /* The SYN-ACK was lost. */
        return;
    }
    /* RFC 5961 3.2: reset only on an exact match. */
    if (flags & RST) {
        if (seq == c->rcv)
            finish(s, c, IP_ERESET);
        else if (!before(seq, c->rcv) && before(seq, c->rcv + (space ? space : 1)))
            challenge(c);
        return;
    }
    /* RFC 9293 3.10.7.4: is any of the segment inside the window? */
    uint32_t span = length + !!(flags & SYN) + !!(flags & FIN);
    bool inside;
    if (!span)
        inside = space ? !before(seq, c->rcv) && before(seq, c->rcv + space) : seq == c->rcv;
    else
        inside = space && ((!before(seq, c->rcv) && before(seq, c->rcv + space)) ||
                           (!before(seq + span - 1, c->rcv) && before(seq + span - 1, c->rcv + space)));
    if (!inside) {
        /* A zero window still takes the ACK of an in-sequence segment. */
        if (!space && seq == c->rcv && (flags & ACK))
            acknowledge(s, c, seq, ack, be16(p + 14), false);
        c->flags |= ACK_NOW;
        return;
    }
    if (flags & SYN) {
        challenge(c); /* RFC 5961 4.2 */
        return;
    }
    if (!(flags & ACK))
        return;
    c->last = s->now;
    if (c->state == IP_TCP_SYN_RECEIVED) {
        if (ack != c->iss + 1) {
            raw_segment(s, c->link, c->local, c->remote, c->local_port, c->remote_port, ack, 0,
                        RST, 0);
            return;
        }
        synchronize(s, c, seq, ack, be16(p + 14));
    }
    if (!acknowledge(s, c, seq, ack, be16(p + 14), !length && !(flags & FIN)))
        return;
    if (fin_acked(c)) {
        if (c->state == IP_TCP_FIN_WAIT_1) {
            c->state = IP_TCP_FIN_WAIT_2;
        } else if (c->state == IP_TCP_CLOSING) {
            enter_time_wait(s, c, false);
            return;
        } else if (c->state == IP_TCP_LAST_ACK) {
            finish(s, c, IP_OK);
            return;
        }
    }
    /* Trim what was already received, then what does not fit. */
    bool fin = flags & FIN;
    if (before(seq, c->rcv)) {
        uint32_t old = c->rcv - seq;
        if (old >= length) {
            if (fin && seq + length != c->rcv)
                fin = false;
            data += length;
            length = 0;
            if (!fin)
                c->flags |= ACK_NOW;
        } else {
            data += old;
            length -= old;
        }
        seq = c->rcv;
    }
    bool open = c->state == IP_TCP_ESTABLISHED || c->state == IP_TCP_FIN_WAIT_1 ||
                c->state == IP_TCP_FIN_WAIT_2;
    if (length && open) {
        if (seq != c->rcv) {
            c->flags |= ACK_NOW; /* Out of order: dropped, duplicate ACK. */
            return;
        }
        unsigned take = min(length, space);
        deliver(c, data, take);
        c->flags |= ACK_NOW;
        if (take < length)
            fin = false;
        seq += take;
    }
    if (fin && open && seq == c->rcv) {
        ++c->rcv;
        c->flags |= PEER_FIN | ACK_NOW;
        if (c->state == IP_TCP_ESTABLISHED) {
            c->state = IP_TCP_CLOSE_WAIT;
        } else if (c->state == IP_TCP_FIN_WAIT_1) {
            if (fin_acked(c))
                enter_time_wait(s, c, true);
            else
                c->state = IP_TCP_CLOSING;
        } else {
            enter_time_wait(s, c, true);
        }
    }
}

void tcp_input(ip_stack_t *s, ip_link_t *link, uint32_t source, uint32_t destination,
               const uint8_t *p, unsigned size)
{
    if (size < 20)
        return;
    unsigned header = (p[12] >> 4) * 4;
    if (header < 20 || header > size || !be16(p) || !be16(p + 2))
        return;
    if (ip_sum(p, size, ip_pseudo(source, destination, PROTO_TCP, size)) != 65535) {
        ++s->stats.checksum;
        return;
    }
    unsigned rport = be16(p), lport = be16(p + 2);
    for (ip_tcp_t *c = s->tcp; c; c = c->next) {
        if (c->local_port == lport && c->remote_port == rport && c->remote == source &&
            c->local == destination && c->link == link) {
            if (c->state == IP_TCP_SYN_SENT)
                syn_sent(s, c, p, header);
            else
                established(s, c, p, size, header);
            return;
        }
    }
    unsigned index = ip_index(s, link);
    for (unsigned i = 0; i < IP_TIME_WAIT; ++i) {
        ip_wait_t *w = &s->wait[i];
        if (w->used && w->link == index && w->local_port == lport && w->remote_port == rport &&
            w->remote == source && w->local == destination) {
            wait_input(s, w, link, p, size, header);
            return;
        }
    }
    listen_input(s, link, destination, source, p, size, header);
}
