/* TCP against a scripted peer, then two stacks over a lossy wire.
 * Covers handshakes, RFC 6528 ISNs, RFC 6298 timing, loss, duplicate
 * ACKs, zero windows, RST in every state, simultaneous close and
 * TIME-WAIT. Nothing leaves the process. */
#include "ip_wire.h"
#include "test.h"
#include "../ip/internal.h"

enum { F = 1, S = 2, R = 4, P = 8, A = 16 };
#define LOCAL 0x0a000001u
#define REMOTE 0x0a000002u

static const uint8_t ME[6] = {2, 0, 0, 0, 0, 1}, PEER[6] = {2, 0, 0, 0, 0, 2};
static const uint8_t MSS1460[4] = {2, 4, 0x05, 0xb4};
static ip_stack_t st;
static wire_t w;
static uint32_t now;

typedef struct {
    unsigned flags, window, sport, dport, mss, size;
    uint32_t seq, ack;
    uint8_t data[1500];
} seg_t;

static void setup(void)
{
    uint8_t seed[32];
    for (unsigned i = 0; i < sizeof seed; ++i)
        seed[i] = i * 7 + 1;
    now = 5000;
    wire_init(&w, ME);
    ip_init(&st, seed, now);
    ip_attach(&st, &w.link);
    ip_configure(&st, &w.link, LOCAL, 0xffffff00, 0);
    ip_arp_add(&st, &w.link, REMOTE, PEER);
}

static void poll(void)
{
    ip_poll(&st, now);
}

static void tick(uint32_t ms)
{
    now += ms;
    poll();
}

static void put(unsigned sport, unsigned dport, uint32_t seq, uint32_t ack, unsigned flags,
                unsigned window, const void *options, unsigned option_size, const void *data,
                unsigned size)
{
    uint8_t f[1600];
    unsigned n = wire_tcp(f, ME, PEER, REMOTE, sport, LOCAL, dport, seq, ack, flags, window,
                          options, option_size, data, size);
    CHECK(wire_put(&w, f, n));
}

/* The next TCP segment the stack sent, skipping other frames. */
static bool take(seg_t *s)
{
    uint8_t f[1600];
    unsigned n;
    while ((n = wire_take(&w, f))) {
        CHECK(wire_valid(f, n));
        if (wire_be16(f + 12) != 0x800 || f[23] != 6)
            continue;
        CHECK(!memcmp(f, PEER, 6) && !memcmp(f + 6, ME, 6));
        CHECK_EQ(wire_be32(f + 26), LOCAL);
        CHECK_EQ(wire_be32(f + 30), REMOTE);
        const uint8_t *t = f + 34;
        unsigned total = wire_be16(f + 16) - 20, header = (t[12] >> 4) * 4;
        memset(s, 0, sizeof *s);
        s->sport = wire_be16(t);
        s->dport = wire_be16(t + 2);
        s->seq = wire_be32(t + 4);
        s->ack = wire_be32(t + 8);
        s->flags = t[13];
        s->window = wire_be16(t + 14);
        if (header == 24 && t[20] == 2 && t[21] == 4)
            s->mss = wire_be16(t + 22);
        s->size = total - header;
        memcpy(s->data, t + header, s->size);
        return true;
    }
    return false;
}

static unsigned pending(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < w.out_count; ++i) {
        const uint8_t *f = w.out[(w.out_head + i) % WIRE_FRAMES];
        n += wire_be16(f + 12) == 0x800 && f[23] == 6;
    }
    return n;
}

static uint8_t rx_a[4][4096], tx_a[4][4096];
static ip_tcp_t pool_tcb[4];
static ip_tcp_t *pool[4] = {&pool_tcb[0], &pool_tcb[1], &pool_tcb[2], &pool_tcb[3]};
static ip_listen_t web;

static void listen80(size_t rx, size_t tx)
{
    for (unsigned i = 0; i < 4; ++i)
        ip_tcp_init(&pool_tcb[i], rx_a[i], rx, tx_a[i], tx);
    CHECK_EQ(ip_tcp_listen(&st, &web, &w.link, 80, pool, 2), IP_OK);
}

/* Passive open from port 2000. Returns the connection. */
static ip_tcp_t *accepted(uint32_t peer_seq, uint32_t *iss, unsigned window)
{
    put(2000, 80, peer_seq, 0, S, window, MSS1460, 4, NULL, 0);
    poll();
    seg_t s;
    CHECK(take(&s));
    CHECK_EQ(s.flags, S | A);
    CHECK_EQ(s.ack, peer_seq + 1);
    *iss = s.seq;
    put(2000, 80, peer_seq + 1, s.seq + 1, A, window, NULL, 0, NULL, 0);
    poll();
    CHECK(!pending());
    for (unsigned i = 0; i < 4; ++i)
        if (pool_tcb[i].state == IP_TCP_ESTABLISHED && pool_tcb[i].remote_port == 2000)
            return &pool_tcb[i];
    CHECK(false);
    return &pool_tcb[0];
}

static void passive_open(void)
{
    setup();
    listen80(2000, 2000);
    put(2000, 80, 1000, 0, S, 8192, (const uint8_t[]){2, 4, 0x04, 0xb0}, 4, NULL, 0);
    poll();
    seg_t s, again;
    CHECK(take(&s));
    CHECK_EQ(s.flags, S | A);
    CHECK_EQ(s.ack, 1001);
    CHECK_EQ(s.mss, IP_MSS);
    CHECK_EQ(s.window, 2000);
    CHECK_EQ(pool_tcb[0].state, IP_TCP_SYN_RECEIVED);
    /* A repeated SYN gets the same SYN-ACK. */
    put(2000, 80, 1000, 0, S, 8192, (const uint8_t[]){2, 4, 0x04, 0xb0}, 4, NULL, 0);
    poll();
    CHECK(take(&again));
    CHECK(again.seq == s.seq && again.ack == s.ack && again.flags == s.flags &&
          again.window == s.window);
    put(2000, 80, 1001, s.seq + 1, A, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK(!pending());
    ip_tcp_t *c = &pool_tcb[0];
    CHECK_EQ(c->state, IP_TCP_ESTABLISHED);
    CHECK_EQ(c->mss, 1200);
    CHECK_EQ(c->window, 8192);
    /* Data is acknowledged at once; the window shrinks until read. */
    put(2000, 80, 1001, s.seq + 1, A | P, 8192, NULL, 0, "0123456789", 10);
    poll();
    seg_t ack;
    CHECK(take(&ack));
    CHECK_EQ(ack.flags, A);
    CHECK_EQ(ack.ack, 1011);
    CHECK_EQ(ack.window, 1990);
    char text[16] = {0};
    CHECK_EQ(ip_tcp_read(c, text, sizeof text), 10);
    CHECK(!memcmp(text, "0123456789", 10));
    poll();
    CHECK(!pending()); /* Too small an opening for a window update. */
    CHECK(ip_tcp_events(c) & IP_TCP_WRITABLE);
    CHECK(!(ip_tcp_events(c) & IP_TCP_READABLE));
    /* An answer and its ACK leave together when written between input and output. */
    put(2000, 80, 1011, s.seq + 1, A | P, 8192, NULL, 0, "ping", 4);
    ip_input(&st, now);
    CHECK_EQ(ip_tcp_read(c, text, 4), 4);
    CHECK_EQ(ip_tcp_write(c, "pong", 4), 4);
    ip_output(&st, now);
    CHECK(take(&ack));
    CHECK_EQ(ack.flags, A | P);
    CHECK_EQ(ack.ack, 1015);
    CHECK(ack.size == 4 && !memcmp(ack.data, "pong", 4));
    CHECK(!pending());
}

/* RFC 6528: a keyed hash of the four-tuple plus a 4 us clock. */
/* A listener for the own subnet hears nobody else, and says nothing. */
static void near_only(void)
{
    static const struct { uint32_t from; bool heard; } peers[] = {
        {REMOTE, true}, {0x0a0000feu, true},
        {0x0a000102u, false}, {0x08080808u, false}, /* Through the router. */
        {0x0a000000u, false}, {0x0a0000ffu, false}, {LOCAL, false},
    };
    for (unsigned near = 0; near < 2; ++near)
        for (unsigned i = 0; i < sizeof peers / sizeof *peers; ++i) {
            if (!near && peers[i].heard)
                continue;
            setup();
            ip_configure(&st, &w.link, LOCAL, 0xffffff00, 0x0a0000feu);
            ip_arp_add(&st, &w.link, 0x0a0000feu, PEER);
            listen80(2000, 2000);
            web.near = near;
            for (unsigned ack = 0; ack < 2; ++ack) {
                uint8_t f[1600];
                unsigned n = wire_tcp(f, ME, PEER, peers[i].from, 2000, LOCAL, 80, 1000, 1, ack ? A : S, 8192,
                                      NULL, 0, NULL, 0);
                CHECK(wire_put(&w, f, n));
                poll();
                unsigned open = 0;
                for (unsigned k = 0; k < 4; ++k)
                    open += pool_tcb[k].state != IP_TCP_FREE;
                if (near)
                    CHECK_EQ(open, peers[i].heard);
                if (near && !peers[i].heard)
                    CHECK_EQ(w.out_count, 0);
                else if (peers[i].from == 0x08080808u)
                    CHECK(w.out_count); /* Heard without the flag. */
            }
        }
}

static void sequence_numbers(void)
{
    setup();
    listen80(2000, 2000);
    put(2000, 80, 1, 0, S, 8192, NULL, 0, NULL, 0);
    put(2001, 80, 1, 0, S, 8192, NULL, 0, NULL, 0);
    poll();
    seg_t a, b, c;
    CHECK(take(&a) && take(&b));
    if (a.dport != 2000) {
        seg_t t = a;
        a = b;
        b = t;
    }
    CHECK(a.dport == 2000 && b.dport == 2001);
    CHECK(a.seq != b.seq);
    put(2000, 80, 2, 0, R, 0, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(pool_tcb[0].state, IP_TCP_FREE); /* Back to the listener. */
    now += 1000;
    put(2000, 80, 1, 0, S, 8192, NULL, 0, NULL, 0);
    poll();
    /* The SYN-ACK to 2001 is repeated at the same moment. */
    while (take(&c) && c.dport != 2000)
        ;
    CHECK_EQ(c.dport, 2000);
    CHECK_EQ(c.seq - a.seq, 250000u);
    /* Another secret gives an unrelated number for the same tuple. */
    uint32_t first = c.seq;
    setup();
    st.secret[0] ^= 1;
    listen80(2000, 2000);
    now = 6000; /* The same clock as the last SYN. */
    put(2000, 80, 1, 0, S, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK(take(&c));
    CHECK(c.seq != first);
}

static ip_tcp_t active;
static uint8_t rx_b[8192], tx_b[8192];

/* Active open with a SYN-ACK from the peer. Returns the peer's view. */
static uint32_t connect_to(unsigned port, unsigned mss, unsigned window, size_t rx, size_t tx,
                           uint32_t *iss)
{
    ip_tcp_init(&active, rx_b, rx, tx_b, tx);
    CHECK_EQ(ip_tcp_connect(&st, &active, REMOTE, port), IP_OK);
    poll();
    seg_t s;
    CHECK(take(&s));
    CHECK_EQ(s.flags, S);
    CHECK_EQ(s.mss, IP_MSS);
    CHECK_EQ(s.window, rx);
    CHECK(s.sport >= 49152);
    *iss = s.seq;
    uint8_t option[4] = {2, 4, mss >> 8, mss & 255};
    now += 20;
    put(port, s.sport, 70000, s.seq + 1, S | A, window, option, 4, NULL, 0);
    poll();
    seg_t ack;
    CHECK(take(&ack));
    CHECK_EQ(ack.flags, A);
    CHECK_EQ(ack.seq, s.seq + 1);
    CHECK_EQ(ack.ack, 70001);
    CHECK_EQ(active.state, IP_TCP_ESTABLISHED);
    CHECK_EQ(active.mss, mss);
    return 70001;
}

static void active_open(void)
{
    setup();
    uint32_t iss;
    connect_to(443, 1000, 8192, 3000, 3000, &iss);
    CHECK_EQ(active.srtt >> 3, 20); /* The handshake gave one sample. */
    CHECK_EQ(active.rto, 1000);
    CHECK_EQ(ip_tcp_error(&active), IP_OK);

    /* Unreachable: no route without a gateway. */
    ip_tcp_t other;
    ip_tcp_init(&other, rx_a[0], 100, tx_a[0], 100);
    CHECK_EQ(ip_tcp_connect(&st, &other, 0x08080808, 53), IP_EUNREACH);
    CHECK_EQ(ip_tcp_connect(&st, &other, 0, 53), IP_EINVAL);
}

static void syn_timeouts(void)
{
    setup();
    ip_tcp_init(&active, rx_b, 1000, tx_b, 1000);
    CHECK_EQ(ip_tcp_connect(&st, &active, REMOTE, 80), IP_OK);
    poll();
    seg_t s;
    CHECK(take(&s) && s.flags == S);
    uint32_t gaps[] = {1000, 2000, 4000, 8000, 16000};
    for (unsigned i = 0; i < 5; ++i) {
        tick(gaps[i] - 1);
        CHECK(!pending());
        tick(1);
        seg_t again;
        CHECK(take(&again));
        CHECK(again.flags == S && again.seq == s.seq);
    }
    tick(32000);
    CHECK(!pending()); /* No RST for an unsynchronized connection. */
    CHECK_EQ(active.state, IP_TCP_CLOSED);
    CHECK_EQ(ip_tcp_error(&active), IP_ETIMEDOUT);
    CHECK(ip_tcp_events(&active) & IP_TCP_DONE);
    ip_tcp_release(&active);
    CHECK_EQ(active.state, IP_TCP_FREE);

    /* RFC 6298 5.7: a repeated SYN and no sample give a 3 s timeout. */
    CHECK_EQ(ip_tcp_connect(&st, &active, REMOTE, 80), IP_OK);
    poll();
    CHECK(take(&s));
    tick(1000);
    CHECK(take(&s));
    put(80, s.sport, 1, s.seq + 1, S | A, 1000, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(active.state, IP_TCP_ESTABLISHED);
    CHECK_EQ(active.rto, 3000);
    CHECK_EQ(active.mss, 536); /* No option: the RFC default. */
}

static void syn_sent_resets(void)
{
    setup();
    ip_tcp_init(&active, rx_b, 1000, tx_b, 1000);
    ip_tcp_connect(&st, &active, REMOTE, 80);
    poll();
    seg_t s;
    CHECK(take(&s));
    /* An unacceptable ACK draws a RST from that ACK's number. */
    put(80, s.sport, 9, s.seq + 77, S | A, 1000, NULL, 0, NULL, 0);
    poll();
    seg_t r;
    CHECK(take(&r));
    CHECK_EQ(r.flags, R);
    CHECK_EQ(r.seq, s.seq + 77);
    CHECK_EQ(active.state, IP_TCP_SYN_SENT);
    /* RST without ACK is ignored, RST with the right ACK refuses. */
    put(80, s.sport, 0, 0, R, 0, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(active.state, IP_TCP_SYN_SENT);
    put(80, s.sport, 0, s.seq + 1, R | A, 0, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(active.state, IP_TCP_CLOSED);
    CHECK_EQ(ip_tcp_error(&active), IP_EREFUSED);
    CHECK(!pending());
}

/* Simultaneous open (RFC 9293 figure 8). */
static void simultaneous_open(void)
{
    setup();
    ip_tcp_init(&active, rx_b, 1000, tx_b, 1000);
    ip_tcp_connect(&st, &active, REMOTE, 80);
    poll();
    seg_t s, a;
    CHECK(take(&s));
    put(80, s.sport, 300, 0, S, 1000, NULL, 0, NULL, 0);
    poll();
    CHECK(take(&a));
    CHECK_EQ(a.flags, S | A);
    CHECK_EQ(a.seq, s.seq);
    CHECK_EQ(a.ack, 301);
    CHECK_EQ(active.state, IP_TCP_SYN_RECEIVED);
    put(80, s.sport, 301, s.seq + 1, S | A, 1000, NULL, 0, NULL, 0);
    poll();
    put(80, s.sport, 301, s.seq + 1, A, 1000, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(active.state, IP_TCP_ESTABLISHED);
}

static uint8_t pattern(uint32_t i)
{
    return (uint8_t)(i * 2654435761u >> 24);
}

/* RFC 6298 estimates, loss, go-back and fast retransmit. */
static void loss_and_timing(void)
{
    setup();
    uint32_t iss;
    uint32_t peer = connect_to(80, 500, 20000, 3000, 6000, &iss);
    uint32_t una = iss + 1;
    uint8_t data[6000];
    for (unsigned i = 0; i < sizeof data; ++i)
        data[i] = pattern(i);
    /* An 800 ms round trip: SRTT 800, RTTVAR 400, RTO 2400. */
    active.srtt = 0;
    CHECK_EQ(ip_tcp_write(&active, data, 100), 100);
    poll();
    seg_t s;
    CHECK(take(&s) && s.size == 100 && s.seq == una);
    now += 800;
    una += 100;
    put(80, active.local_port, peer, una, A, 20000, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(active.rto, 2400);
    CHECK_EQ(ip_tcp_write(&active, data + 100, 100), 100);
    poll();
    CHECK(take(&s));
    now += 800;
    una += 100;
    put(80, active.local_port, peer, una, A, 20000, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(active.rto, 2000); /* RTTVAR 300 */

    /* Four segments of 500 fit cwnd. Lose them all. */
    unsigned queued = ip_tcp_write(&active, data, 2000);
    CHECK_EQ(queued, 2000);
    poll();
    CHECK_EQ(pending(), 4);
    wire_drop(&w);
    tick(1999);
    CHECK(!pending());
    tick(1);
    CHECK(take(&s));
    CHECK_EQ(s.seq, una); /* Only the oldest segment: cwnd fell to one MSS. */
    CHECK_EQ(s.size, 500);
    CHECK(!memcmp(s.data, data, 500));
    CHECK(!pending());
    CHECK_EQ(active.rto, 4000);
    put(80, active.local_port, peer, una + 500, A, 20000, NULL, 0, NULL, 0);
    poll();
    una += 500;
    unsigned got = 0;
    while (take(&s)) {
        CHECK_EQ(s.seq, una + got);
        CHECK(!memcmp(s.data, data + 500 + got, s.size));
        got += s.size;
    }
    CHECK(got > 0 && got <= 1000); /* Slow start from one MSS. */
    put(80, active.local_port, peer, una + 1500, A, 20000, NULL, 0, NULL, 0);
    poll();
    una += 1500;
    wire_drop(&w);

    /* Three duplicate ACKs resend the oldest segment at once. */
    active.cwnd = 4000;
    CHECK_EQ(ip_tcp_write(&active, data, 2000), 2000);
    poll();
    CHECK_EQ(pending(), 4);
    wire_drop(&w);
    put(80, active.local_port, peer, una + 500, A, 20000, NULL, 0, NULL, 0);
    poll();
    wire_drop(&w);
    for (unsigned i = 0; i < 3; ++i) {
        CHECK(!pending());
        put(80, active.local_port, peer, una + 500, A, 20000, NULL, 0, NULL, 0);
        poll();
    }
    CHECK(take(&s));
    CHECK_EQ(s.seq, una + 500);
    CHECK_EQ(s.size, 500);
    CHECK(!memcmp(s.data, data + 500, 500));
    CHECK(!pending());
    CHECK_EQ(active.ssthresh, 1000);
}

static void zero_window(void)
{
    setup();
    uint32_t iss;
    uint32_t peer = connect_to(80, 1000, 0, 2000, 2000, &iss);
    CHECK_EQ(ip_tcp_write(&active, "hello", 5), 5);
    poll();
    CHECK(!pending()); /* Nothing fits a zero window. */
    tick(1000);
    seg_t s;
    CHECK(take(&s));
    CHECK_EQ(s.seq, iss); /* A probe below SND.UNA carries no data. */
    CHECK_EQ(s.size, 0);
    CHECK_EQ(s.flags, A);
    put(80, active.local_port, peer, iss + 1, A, 0, NULL, 0, NULL, 0);
    poll();
    /* The backoff keeps growing while the peer answers with zero. */
    tick(1999);
    CHECK(!pending());
    tick(1);
    CHECK(take(&s) && s.size == 0);
    put(80, active.local_port, peer, iss + 1, A, 0, NULL, 0, NULL, 0);
    tick(3999);
    CHECK(!pending());
    tick(1);
    CHECK(take(&s) && s.size == 0);
    /* The window opens: the data leaves at once. */
    put(80, active.local_port, peer, iss + 1, A, 100, NULL, 0, NULL, 0);
    poll();
    CHECK(take(&s));
    CHECK(s.size == 5 && !memcmp(s.data, "hello", 5) && s.seq == iss + 1);
    put(80, active.local_port, peer, iss + 6, A, 0, NULL, 0, NULL, 0);
    poll();

    /* A peer that never answers its probes is given up on. */
    ip_tcp_write(&active, "x", 1);
    unsigned probes = 0;
    for (unsigned i = 0; i < 1000 && active.state == IP_TCP_ESTABLISHED; ++i) {
        tick(1000);
        while (take(&s))
            probes += !(s.flags & R);
    }
    CHECK_EQ(active.state, IP_TCP_CLOSED);
    CHECK_EQ(ip_tcp_error(&active), IP_ETIMEDOUT);
    CHECK_EQ(probes, 12);
}

static void receive_window(void)
{
    setup();
    listen80(1000, 1000);
    uint32_t iss;
    put(2000, 80, 10, 0, S, 8192, NULL, 0, NULL, 0); /* no MSS option: 536 */
    poll();
    seg_t s;
    CHECK(take(&s));
    CHECK_EQ(s.window, 1000);
    iss = s.seq;
    put(2000, 80, 11, iss + 1, A, 8192, NULL, 0, NULL, 0);
    poll();
    ip_tcp_t *c = &pool_tcb[0];
    uint8_t data[1000];
    memset(data, 'a', sizeof data);
    put(2000, 80, 11, iss + 1, A, 8192, NULL, 0, data, 600);
    poll();
    CHECK(take(&s) && s.ack == 611 && s.window == 400);
    put(2000, 80, 611, iss + 1, A, 8192, NULL, 0, data, 400);
    poll();
    CHECK(take(&s) && s.ack == 1011 && s.window == 0);
    /* A zero window refuses data but still answers with an ACK. */
    put(2000, 80, 1011, iss + 1, A, 8192, NULL, 0, "z", 1);
    poll();
    CHECK(take(&s) && s.ack == 1011 && s.window == 0);
    uint8_t out[1000];
    CHECK_EQ(ip_tcp_read(c, out, 300), 300);
    poll();
    CHECK(!pending()); /* 300 is less than an MSS: no update yet. */
    CHECK_EQ(ip_tcp_read(c, out, 300), 300);
    poll();
    CHECK(take(&s));
    CHECK_EQ(s.flags, A);
    CHECK_EQ(s.window, 600);
    /* Out of order data is dropped and the ACK repeats. */
    put(2000, 80, 1111, iss + 1, A, 8192, NULL, 0, data, 50);
    poll();
    CHECK(take(&s) && s.ack == 1011);
    CHECK_EQ(c->rx_used, 400);
    put(2000, 80, 1011, iss + 1, A, 8192, NULL, 0, data, 100);
    poll();
    CHECK(take(&s) && s.ack == 1111);
    /* Overlap with old bytes: only the new part is kept. */
    uint8_t overlap[60];
    memset(overlap, 'a', 50);
    memcpy(overlap + 50, "0123456789", 10);
    put(2000, 80, 1061, iss + 1, A, 8192, NULL, 0, overlap, 60);
    poll();
    CHECK(take(&s) && s.ack == 1121);
    CHECK_EQ(c->rx_used, 510);
    CHECK_EQ(ip_tcp_read(c, out, 1000), 510);
    CHECK(!memcmp(out + 500, "0123456789", 10));
}

/* Data the peer acknowledges beyond SND.NXT is dropped; SYN gets a challenge. */
static void challenges(void)
{
    setup();
    listen80(1000, 1000);
    uint32_t iss;
    ip_tcp_t *c = accepted(100, &iss, 8192);
    seg_t s;
    put(2000, 80, 101, iss + 50, A, 8192, NULL, 0, "data", 4);
    poll();
    CHECK(take(&s) && s.flags == A && s.ack == 101);
    CHECK_EQ(c->rx_used, 0);
    put(2000, 80, 101, 0, S, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK(take(&s) && s.flags == A && s.ack == 101);
    CHECK_EQ(c->state, IP_TCP_ESTABLISHED);
    /* RST inside the window but not at RCV.NXT: challenge ACK. */
    put(2000, 80, 150, 0, R, 0, NULL, 0, NULL, 0);
    poll();
    CHECK(take(&s) && s.flags == A);
    CHECK_EQ(c->state, IP_TCP_ESTABLISHED);
    /* Outside the window: silence. */
    put(2000, 80, 100000, 0, R, 0, NULL, 0, NULL, 0);
    poll();
    CHECK(!pending());
    CHECK_EQ(c->state, IP_TCP_ESTABLISHED);
    /* Closed ports and stray ACKs get a RST. */
    put(2001, 81, 7, 0, S, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK(take(&s) && s.flags == (R | A) && s.ack == 8 && s.seq == 0 && s.window == 0);
    put(2002, 80, 7, 1234, A, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK(take(&s) && s.flags == R && s.seq == 1234);
    put(2002, 80, 7, 1234, R | A, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK(!pending()); /* Never a RST for a RST. */
}

enum { ESTABLISHED, FIN_WAIT_1, FIN_WAIT_2, CLOSE_WAIT, CLOSING, LAST_ACK, TIME_WAIT };

/* Bring a passive connection into a state. Returns its RCV.NXT. */
static uint32_t into(unsigned state, ip_tcp_t **out, uint32_t *iss)
{
    setup();
    listen80(1000, 1000);
    ip_tcp_t *c = accepted(100, iss, 8192);
    *out = c;
    uint32_t rcv = 101;
    seg_t s;
    if (state == FIN_WAIT_1 || state == FIN_WAIT_2 || state == CLOSING || state == TIME_WAIT) {
        ip_tcp_shutdown(c);
        poll();
        CHECK(take(&s) && s.flags == (F | A));
        CHECK_EQ(c->state, IP_TCP_FIN_WAIT_1);
        if (state == FIN_WAIT_2 || state == TIME_WAIT) {
            put(2000, 80, rcv, *iss + 2, A, 8192, NULL, 0, NULL, 0);
            poll();
            CHECK_EQ(c->state, IP_TCP_FIN_WAIT_2);
        }
        if (state == CLOSING || state == TIME_WAIT) {
            put(2000, 80, rcv, state == CLOSING ? *iss + 1 : *iss + 2, F | A, 8192, NULL, 0,
                NULL, 0);
            ++rcv;
            poll();
            CHECK(take(&s) && s.flags == A && s.ack == rcv);
            CHECK_EQ(c->state, state == CLOSING ? IP_TCP_CLOSING : IP_TCP_CLOSED);
        }
    }
    if (state == CLOSE_WAIT || state == LAST_ACK) {
        put(2000, 80, rcv, *iss + 1, F | A, 8192, NULL, 0, NULL, 0);
        ++rcv;
        poll();
        CHECK(take(&s) && s.flags == A && s.ack == rcv);
        CHECK_EQ(c->state, IP_TCP_CLOSE_WAIT);
        CHECK(ip_tcp_events(c) & IP_TCP_EOF);
        if (state == LAST_ACK) {
            ip_tcp_close(c);
            poll();
            CHECK(take(&s) && s.flags == (F | A));
            CHECK_EQ(c->state, IP_TCP_LAST_ACK);
        }
    }
    return rcv;
}

static void resets(void)
{
    static const char *const names[] = {"ESTABLISHED", "FIN-WAIT-1", "FIN-WAIT-2",
                                        "CLOSE-WAIT", "CLOSING", "LAST-ACK", "TIME-WAIT"};
    for (unsigned state = ESTABLISHED; state <= TIME_WAIT; ++state) {
        ip_tcp_t *c;
        uint32_t iss, rcv = into(state, &c, &iss);
        put(2000, 80, rcv, 0, R, 0, NULL, 0, NULL, 0);
        poll();
        CHECK(!pending());
        if (state == TIME_WAIT) {
            /* RFC 1337: the entry survives and still answers a FIN. */
            put(2000, 80, rcv - 1, iss + 2, F | A, 8192, NULL, 0, NULL, 0);
            poll();
            seg_t s;
            CHECK(take(&s) && s.flags == A && s.ack == rcv);
            CHECK_EQ(c->error, IP_OK);
        } else if (c->state != IP_TCP_CLOSED || c->error != IP_ERESET) {
            printf("RST in %s left state %u error %d\n", names[state], c->state, c->error);
            CHECK(false);
        }
    }
    /* SYN-RECEIVED from a listener goes back to FREE. */
    setup();
    listen80(1000, 1000);
    put(2000, 80, 5, 0, S, 8192, NULL, 0, NULL, 0);
    poll();
    seg_t s;
    CHECK(take(&s));
    CHECK_EQ(pool_tcb[0].state, IP_TCP_SYN_RECEIVED);
    put(2000, 80, 6, 0, R, 0, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(pool_tcb[0].state, IP_TCP_FREE);
}

static void closes(void)
{
    /* Simultaneous close: CLOSING, then TIME-WAIT once our FIN is acked. */
    ip_tcp_t *c;
    uint32_t iss, rcv = into(CLOSING, &c, &iss);
    put(2000, 80, rcv, iss + 2, A, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(c->state, IP_TCP_CLOSED);
    CHECK_EQ(c->error, IP_OK);
    CHECK(!pending()); /* Their FIN was already acknowledged. */
    /* TIME-WAIT answers a repeated FIN and holds the tuple for 2 MSL. */
    seg_t s;
    put(2000, 80, rcv - 1, iss + 2, F | A, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK(take(&s) && s.flags == A && s.ack == rcv && s.seq == iss + 2);
    tick(59999);
    put(2000, 80, rcv, iss + 2, A, 8192, NULL, 0, "late", 4);
    poll();
    CHECK(take(&s) && s.flags == A); /* Still remembered, restarted by the FIN. */
    tick(60000);
    put(2000, 80, rcv, iss + 2, A, 8192, NULL, 0, "late", 4);
    poll();
    CHECK(take(&s) && s.flags == R); /* Forgotten: the listener refuses it. */

    /* A new SYN with a higher number takes over a TIME-WAIT tuple. */
    rcv = into(TIME_WAIT, &c, &iss);
    ip_tcp_release(c);
    put(2000, 80, rcv + 100000, 0, S, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK(take(&s) && s.flags == (S | A) && s.ack == rcv + 100001);

    /* LAST-ACK ends when the FIN is acknowledged. */
    rcv = into(LAST_ACK, &c, &iss);
    put(2000, 80, rcv, iss + 2, A, 8192, NULL, 0, NULL, 0);
    poll();
    CHECK_EQ(c->state, IP_TCP_CLOSED);
    CHECK_EQ(c->error, IP_OK);

    /* FIN-WAIT-2 after close gives up after a minute of silence. */
    rcv = into(FIN_WAIT_2, &c, &iss);
    ip_tcp_close(c);
    tick(59000);
    CHECK_EQ(c->state, IP_TCP_FIN_WAIT_2);
    tick(1000);
    CHECK_EQ(c->state, IP_TCP_CLOSED);
    CHECK_EQ(c->error, IP_ETIMEDOUT);

    /* Left in FIN-WAIT-2 it is free at once, and the FIN still gets its ACK. */
    rcv = into(FIN_WAIT_1, &c, &iss);
    CHECK(!ip_tcp_leave(&st, c) && c->state == IP_TCP_FIN_WAIT_1);
    rcv = into(FIN_WAIT_2, &c, &iss);
    CHECK(ip_tcp_leave(&st, c));
    CHECK_EQ(c->state, IP_TCP_CLOSED);
    CHECK_EQ(c->error, IP_OK);
    poll();
    CHECK(!pending());
    for (unsigned i = 0; i < 2; ++i) {
        put(2000, 80, rcv, iss + 2, F | A, 8192, NULL, 0, NULL, 0);
        poll();
        CHECK(take(&s) && s.flags == A && s.ack == rcv + 1 && s.seq == iss + 2);
    }

    /* Data after close is acknowledged and dropped. The window stays that of
     * the buffer. */
    rcv = into(FIN_WAIT_2, &c, &iss);
    ip_tcp_close(c);
    put(2000, 80, rcv, iss + 2, A, 8192, NULL, 0, "dropped", 7);
    poll();
    CHECK(take(&s) && s.ack == rcv + 7);
    CHECK_EQ(s.window, 1000);
    CHECK(!(ip_tcp_events(c) & IP_TCP_READABLE));
}

static void retries_and_deadlines(void)
{
    setup();
    uint32_t iss;
    connect_to(80, 1000, 8000, 2000, 2000, &iss);
    CHECK_EQ(ip_tcp_write(&active, "never acknowledged", 18), 18);
    poll();
    seg_t s;
    CHECK(take(&s));
    uint32_t expect[] = {1000, 2000, 4000, 8000, 16000, 32000, 60000, 60000};
    for (unsigned i = 0; i < 8; ++i) {
        tick(expect[i] - 1);
        CHECK(!pending());
        tick(1);
        CHECK(take(&s) && s.size == 18);
    }
    tick(60000);
    CHECK(take(&s) && s.flags == R);
    CHECK_EQ(active.state, IP_TCP_CLOSED);
    CHECK_EQ(ip_tcp_error(&active), IP_ETIMEDOUT);

    setup();
    connect_to(80, 1000, 8000, 2000, 2000, &iss);
    ip_tcp_deadline(&active, now + 500);
    CHECK_EQ(ip_wait(&st, now), 500);
    tick(499);
    CHECK_EQ(active.state, IP_TCP_ESTABLISHED);
    tick(1);
    CHECK(take(&s) && s.flags == R);
    CHECK_EQ(ip_tcp_error(&active), IP_ETIMEDOUT);

    /* A fixed number of connections. */
    setup();
    static ip_tcp_t many[IP_TCP_MAX + 1];
    static uint8_t buffers[IP_TCP_MAX + 1][2][64];
    for (unsigned i = 0; i <= IP_TCP_MAX; ++i) {
        ip_tcp_init(&many[i], buffers[i][0], 64, buffers[i][1], 64);
        CHECK_EQ(ip_tcp_connect(&st, &many[i], REMOTE, 1000 + i), i < IP_TCP_MAX ? IP_OK : IP_EFULL);
    }
    ip_tcp_abort(&st, &many[0]);
    CHECK_EQ(ip_tcp_error(&many[0]), IP_EABORTED);
    CHECK_EQ(ip_tcp_connect(&st, &many[IP_TCP_MAX], REMOTE, 999), IP_OK);
    /* Losing the address ends every connection on it. */
    ip_configure(&st, &w.link, 0, 0, 0);
    CHECK_EQ(many[1].state, IP_TCP_CLOSED);
    CHECK_EQ(ip_tcp_error(&many[1]), IP_EABORTED);
}

/* Two stacks, one wire with loss, duplicates, reordering and damage. */
typedef struct {
    ip_stack_t ip;
    wire_t wire;
} host_t;

static host_t hosts[2];
static uint32_t rng = 1;

static uint32_t next_random(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static unsigned carry(wire_t *from, wire_t *to, unsigned loss, bool damage)
{
    uint8_t f[1600], held[1600];
    unsigned n, moved = 0, held_size = 0;
    while ((n = wire_take(from, f))) {
        ++moved;
        uint32_t r = next_random() % 100;
        if (r < loss)
            continue;
        if (damage && r < loss + 2)
            f[14 + next_random() % (n - 14)] ^= 1 << (next_random() % 8);
        if (r >= 97 && !held_size) {
            memcpy(held, f, n); /* Swap with the next frame. */
            held_size = n;
            continue;
        }
        wire_put(to, f, n);
        if (r == 96)
            wire_put(to, f, n);
        if (held_size) {
            wire_put(to, held, held_size);
            held_size = 0;
        }
    }
    if (held_size)
        wire_put(to, held, held_size);
    return moved;
}

static void bulk(unsigned loss, bool damage, size_t rx, size_t tx, unsigned size)
{
    static const uint8_t macs[2][6] = {{2, 0, 0, 0, 0, 0xa}, {2, 0, 0, 0, 0, 0xb}};
    static uint8_t buf[4][16384];
    static uint8_t sent[2][300000], got[2][300000];
    uint32_t addr[2] = {0xc0a80001, 0xc0a80002};
    for (unsigned i = 0; i < 2; ++i) {
        uint8_t seed[32] = {(uint8_t)(i + 40)};
        wire_init(&hosts[i].wire, macs[i]);
        ip_init(&hosts[i].ip, seed, now);
        ip_attach(&hosts[i].ip, &hosts[i].wire.link);
        ip_configure(&hosts[i].ip, &hosts[i].wire.link, addr[i], 0xffffff00, 0);
    }
    ip_tcp_t client, server;
    ip_tcp_t *list[1] = {&server};
    ip_listen_t l;
    ip_tcp_init(&client, buf[0], rx, buf[1], tx);
    ip_tcp_init(&server, buf[2], rx, buf[3], tx);
    CHECK_EQ(ip_tcp_listen(&hosts[1].ip, &l, NULL, 7000, list, 1), IP_OK);
    CHECK_EQ(ip_tcp_connect(&hosts[0].ip, &client, addr[1], 7000), IP_OK);
    ip_tcp_t *ends[2] = {&client, &server};
    for (unsigned i = 0; i < 2; ++i)
        for (unsigned j = 0; j < size; ++j)
            sent[i][j] = pattern(j * 3 + i * 7 + loss);
    unsigned written[2] = {0}, read[2] = {0};
    bool shut[2] = {false};
    unsigned rounds = 0;
    for (; rounds < 200000; ++rounds) {
        now += 1 + (next_random() % 4 == 0) * 20;
        for (unsigned i = 0; i < 2; ++i) {
            ip_input(&hosts[i].ip, now);
            ip_tcp_t *c = ends[i];
            if (c->state >= IP_TCP_ESTABLISHED || c->state == IP_TCP_CLOSED) {
                read[i] += ip_tcp_read(c, got[i] + read[i], size - read[i] < 700 ? size - read[i] : 700);
                if (written[i] < size)
                    written[i] += ip_tcp_write(c, sent[i] + written[i], size - written[i] < 900 ? size - written[i] : 900);
                if (written[i] == size && !shut[i]) {
                    ip_tcp_shutdown(c);
                    shut[i] = true;
                }
            }
            ip_output(&hosts[i].ip, now);
        }
        carry(&hosts[0].wire, &hosts[1].wire, loss, damage);
        carry(&hosts[1].wire, &hosts[0].wire, loss, damage);
        if (client.state == IP_TCP_CLOSED && server.state == IP_TCP_CLOSED)
            break;
    }
    /* Data received before the close stays readable. */
    for (unsigned i = 0; i < 2; ++i)
        read[i] += ip_tcp_read(ends[i], got[i] + read[i], size - read[i]);
    if (read[0] != size || read[1] != size || client.error || server.error)
        printf("bulk loss %u: read %u %u of %u, states %u %u errors %d %d, rounds %u\n", loss,
               read[0], read[1], size, client.state, server.state, client.error, server.error,
               rounds);
    CHECK_EQ(read[0], size);
    CHECK_EQ(read[1], size);
    CHECK(!memcmp(got[0], sent[1], size));
    CHECK(!memcmp(got[1], sent[0], size));
    CHECK_EQ(client.state, IP_TCP_CLOSED);
    CHECK_EQ(server.state, IP_TCP_CLOSED);
    CHECK_EQ(client.error, IP_OK);
    CHECK_EQ(server.error, IP_OK);
}

/* Garbage in every state must never break the stack. */
static void robustness(void)
{
    setup();
    listen80(1000, 1000);
    uint32_t iss;
    ip_tcp_t *c = accepted(100, &iss, 8192);
    uint8_t valid[1600], f[1600];
    unsigned n = wire_tcp(valid, ME, PEER, REMOTE, 2000, LOCAL, 80, 101, iss + 1, A | P, 8192,
                          MSS1460, 4, "payload", 7);
    for (unsigned i = 0; i < 60000; ++i) {
        unsigned kind = next_random() % 4;
        unsigned size = n;
        memcpy(f, valid, n);
        if (kind == 0) {
            size = next_random() % (n + 1);
        } else if (kind == 1) {
            for (unsigned k = 0; k < 1 + next_random() % 4; ++k)
                f[14 + next_random() % (n - 14)] ^= 1 << (next_random() % 8);
        } else if (kind == 2) {
            size = 14 + next_random() % 1500;
            for (unsigned k = 14; k < size; ++k)
                f[k] = next_random();
            f[12] = 8;
            f[13] = 0;
            if (next_random() % 2) {
                f[14] = 0x45;
                f[23] = 6;
            }
        } else {
            /* A well-formed segment with random header fields. */
            uint8_t t[40];
            for (unsigned k = 0; k < sizeof t; ++k)
                t[k] = next_random();
            size = wire_tcp(f, ME, PEER, REMOTE, 2000, LOCAL, 80, next_random(), next_random(),
                            next_random() & 63, next_random(), t, (next_random() % 11) * 4,
                            "x", next_random() % 2);
        }
        wire_put(&w, f, size);
        tick(next_random() % 50);
        wire_drop(&w);
        uint8_t sink[1000];
        ip_tcp_read(c, sink, sizeof sink);
        if (c->state == IP_TCP_CLOSED)
            ip_tcp_release(c);
    }
    /* Still serves a fresh connection afterwards. */
    for (unsigned i = 0; i < 4; ++i)
        if (pool_tcb[i].state != IP_TCP_FREE)
            ip_tcp_abort(&st, &pool_tcb[i]), ip_tcp_release(&pool_tcb[i]);
    tick(120000);
    wire_drop(&w);
    put(3000, 80, 1, 0, S, 8192, NULL, 0, NULL, 0);
    poll();
    seg_t s;
    CHECK(take(&s) && s.flags == (S | A));
}

int main(void)
{
    passive_open();
    near_only();
    sequence_numbers();
    active_open();
    syn_timeouts();
    syn_sent_resets();
    simultaneous_open();
    loss_and_timing();
    zero_window();
    receive_window();
    challenges();
    resets();
    closes();
    retries_and_deadlines();
    now = 100;
    bulk(0, false, 8192, 8192, 200000);
    for (unsigned loss = 1; loss <= 20; loss += 6)
        bulk(loss, true, 1777, 1333, 60000);
    bulk(5, true, 1460, 1460, 30000);
    robustness();
    if (!test_failures)
        puts("TCP against a scripted peer and over a lossy wire passes");
    TEST_END();
}
