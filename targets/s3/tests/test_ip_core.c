/* Ethernet, ARP, IPv4, ICMP echo and UDP against a virtual wire:
 * RFC vectors, neighbour cache timing, routing limits, input checks
 * and random or damaged frames. */
#include "ip_wire.h"
#include "test.h"
#include "../ip/internal.h"

#define LOCAL 0x0a000001u  /* 10.0.0.1 */
#define REMOTE 0x0a000002u /* 10.0.0.2 */
#define GATEWAY 0x0a0000feu
#define FAR 0x08080808u
#define GROUP 0xe00000fbu /* 224.0.0.251 */

static const uint8_t ME[6] = {2, 0, 0, 0, 0, 1}, PEER[6] = {2, 0, 0, 0, 0, 2},
                     ROUTER[6] = {2, 0, 0, 0, 0, 0xfe}, ALL[6] = {255, 255, 255, 255, 255, 255};
static ip_stack_t st;
static wire_t w;
static uint32_t now;

static void setup(bool private, uint32_t gateway)
{
    uint8_t seed[32] = {1, 2, 3};
    now = 1000;
    wire_init(&w, ME);
    w.link.private = private;
    ip_init(&st, seed, now);
    CHECK(ip_attach(&st, &w.link));
    ip_configure(&st, &w.link, LOCAL, 0xffffff00, gateway);
}

static void poll(void)
{
    ip_poll(&st, now);
}

/* At most IP_BUDGET frames are taken per poll. */
static void drain(void)
{
    while (w.in_count)
        poll();
}

static void tick(uint32_t ms)
{
    now += ms;
    poll();
}

/* An ARP packet from a host. */
static void arp(unsigned op, const uint8_t to[6], const uint8_t mac[6], uint32_t sender,
                const uint8_t target_mac[6], uint32_t target)
{
    uint8_t f[60] = {0};
    memcpy(f, to, 6);
    memcpy(f + 6, mac, 6);
    wire_put16(f + 12, 0x806);
    memcpy(f + 14, "\0\1\10\0\6\4\0", 7);
    f[21] = op;
    memcpy(f + 22, mac, 6);
    wire_put32(f + 28, sender);
    memcpy(f + 32, target_mac, 6);
    wire_put32(f + 38, target);
    CHECK(wire_put(&w, f, sizeof f));
}

static unsigned taken;
static uint8_t frame[1600];

static bool take(void)
{
    taken = wire_take(&w, frame);
    if (taken)
        CHECK(wire_valid(frame, taken));
    return taken;
}

static ip_datagram_t last;
static uint8_t last_data[1500];

static void got(void *context, ip_udp_t *u, const ip_datagram_t *d)
{
    (void)u;
    ++*(unsigned *)context;
    last = *d;
    if (d->size)
        memcpy(last_data, d->data, d->size);
    last.data = last_data;
}

static void checksum(void)
{
    /* RFC 1071 section 3: the example adds up to ddf2. */
    static const uint8_t bytes[] = {0x00, 0x01, 0xf2, 0x03, 0xf4, 0xf5, 0xf6, 0xf7};
    CHECK_EQ(ip_sum(bytes, sizeof bytes, 0), 0xddf2);
    /* An odd length pads with a zero byte. */
    CHECK_EQ(ip_sum(bytes, 7, 0), (0x0001 + 0xf203 + 0xf4f5 + 0xf600) % 65535);
    /* A header with its checksum in place sums to all ones. */
    uint8_t f[100];
    wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 2, "x", 1);
    CHECK_EQ(ip_sum(f + 14, 20, 0), 65535);
}

static void arp_answers(void)
{
    setup(false, 0);
    /* A request for our address is answered to the asker. */
    arp(1, ALL, PEER, REMOTE, (const uint8_t[6]){0}, LOCAL);
    poll();
    CHECK(take());
    CHECK(!memcmp(frame, PEER, 6) && !memcmp(frame + 6, ME, 6));
    CHECK_EQ(wire_be16(frame + 12), 0x806);
    CHECK_EQ(wire_be16(frame + 20), 2);
    CHECK(!memcmp(frame + 22, ME, 6));
    CHECK_EQ(wire_be32(frame + 28), LOCAL);
    CHECK(!memcmp(frame + 32, PEER, 6));
    CHECK_EQ(wire_be32(frame + 38), REMOTE);
    CHECK_EQ(taken, 60); /* Padded to the Ethernet minimum. */
    /* The asker is learned: UDP to it leaves at once. */
    ip_udp_t u;
    unsigned count = 0;
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 5000, got, &count), IP_OK);
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 7, "hi", 2), IP_OK);
    CHECK(take() && !memcmp(frame, PEER, 6));
    /* Requests for other hosts are neither answered nor learned. */
    arp(1, ALL, (const uint8_t[6]){2, 0, 0, 0, 0, 3}, 0x0a000003, (const uint8_t[6]){0},
        0x0a000009);
    poll();
    CHECK(!take());
    CHECK_EQ(ip_udp_send(&st, &u, 0x0a000003, 7, "hi", 2), IP_AGAIN);
    /* Broadcast senders, our own address and loopback are ignored. */
    arp(1, ALL, ALL, 0x0a000004, (const uint8_t[6]){0}, LOCAL);
    arp(1, ALL, (const uint8_t[6]){2, 0, 0, 0, 0, 5}, LOCAL, (const uint8_t[6]){0}, LOCAL);
    arp(1, ALL, (const uint8_t[6]){2, 0, 0, 0, 0, 6}, 0x7f000001, (const uint8_t[6]){0}, LOCAL);
    wire_drop(&w);
    poll();
    while (take())
        CHECK(wire_be16(frame + 12) != 0x806 || wire_be16(frame + 20) != 2);
    /* An ARP probe (sender 0) is answered and learns nothing. */
    arp(1, ALL, (const uint8_t[6]){2, 0, 0, 0, 0, 7}, 0, (const uint8_t[6]){0}, LOCAL);
    poll();
    CHECK(take() && wire_be16(frame + 20) == 2 && wire_be32(frame + 38) == 0);
    /* Truncated ARP and other hardware types are ignored. */
    uint8_t f[60] = {0};
    memcpy(f, ALL, 6);
    memcpy(f + 6, PEER, 6);
    wire_put16(f + 12, 0x806);
    memcpy(f + 14, "\0\6\10\0\6\4\0\1", 8);
    wire_put32(f + 38, LOCAL);
    wire_put(&w, f, 60);
    wire_put(&w, f, 30);
    poll();
    CHECK(!take());
}

static void arp_resolution(void)
{
    setup(false, 0);
    ip_udp_t u;
    unsigned count = 0;
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 5000, got, &count), IP_OK);
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 7, "a", 1), IP_AGAIN);
    CHECK(take());
    CHECK(!memcmp(frame, ALL, 6));
    CHECK_EQ(wire_be16(frame + 20), 1);
    CHECK_EQ(wire_be32(frame + 28), LOCAL);
    CHECK_EQ(wire_be32(frame + 38), REMOTE);
    /* Asking again within a second sends nothing more. */
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 7, "a", 1), IP_AGAIN);
    CHECK(!take());
    CHECK_EQ(ip_wait(&st, now), 1000);
    tick(999);
    CHECK(!take());
    tick(1);
    CHECK(take() && wire_be16(frame + 20) == 1); /* The timer repeats it. */
    /* Three seconds after the last use the entry is dropped. */
    tick(1000);
    CHECK(take());
    tick(1000);
    CHECK(!take());
    CHECK_EQ(ip_wait(&st, now), UINT32_MAX);
    /* An answer makes the next send go straight to the host. */
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 7, "a", 1), IP_AGAIN);
    CHECK(take());
    arp(2, ME, PEER, REMOTE, ME, LOCAL);
    poll();
    CHECK(!take());
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 7, "a", 1), IP_OK);
    CHECK(take() && !memcmp(frame, PEER, 6));
    /* Entries expire after five minutes. */
    tick(300000);
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 7, "a", 1), IP_AGAIN);
    wire_drop(&w);

    /* A full cache replaces the oldest entry but never a static one. */
    setup(false, 0);
    CHECK(ip_arp_add(&st, &w.link, REMOTE, PEER));
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 5000, got, &count), IP_OK);
    for (unsigned i = 0; i < 3 * IP_ARP; ++i) {
        uint8_t mac[6] = {2, 0, 0, 0, 1, (uint8_t)i};
        arp(1, ALL, mac, 0x0a000010 + i, (const uint8_t[6]){0}, LOCAL);
        tick(10);
        wire_drop(&w);
    }
    tick(400000);
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 7, "a", 1), IP_OK);
    CHECK(take() && !memcmp(frame, PEER, 6));
    /* An ARP reply cannot change a static entry. */
    arp(2, ME, (const uint8_t[6]){2, 9, 9, 9, 9, 9}, REMOTE, ME, LOCAL);
    poll();
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 7, "a", 1), IP_OK);
    CHECK(take() && !memcmp(frame, PEER, 6));
    /* The busy driver: nothing taken, nothing sent. */
    w.busy = true;
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 7, "a", 1), IP_AGAIN);
    arp(1, ALL, PEER, REMOTE, (const uint8_t[6]){0}, LOCAL);
    poll();
    CHECK_EQ(w.in_count, 1);
    w.busy = false;
    poll();
    CHECK_EQ(w.in_count, 0);
    CHECK(take());
}

static void routing(void)
{
    ip_udp_t u;
    unsigned count = 0;
    /* No gateway: off-link and martian destinations are unreachable. */
    setup(false, 0);
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 0, got, &count), IP_OK);
    CHECK(u.port >= 49152);
    CHECK_EQ(ip_udp_send(&st, &u, FAR, 53, "q", 1), IP_EUNREACH);
    CHECK_EQ(ip_udp_send(&st, &u, 0x7f000001, 53, "q", 1), IP_EUNREACH);
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 0, "q", 1), IP_EINVAL);
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 1, frame, IP_MTU - 27), IP_EINVAL);
    /* A gateway carries the rest, resolved by ARP. */
    setup(false, GATEWAY);
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 0, got, &count), IP_OK);
    CHECK_EQ(ip_udp_send(&st, &u, FAR, 53, "q", 1), IP_AGAIN);
    CHECK(take() && wire_be32(frame + 38) == GATEWAY);
    arp(2, ME, ROUTER, GATEWAY, ME, LOCAL);
    poll();
    CHECK_EQ(ip_udp_send(&st, &u, FAR, 53, "q", 1), IP_OK);
    CHECK(take());
    CHECK(!memcmp(frame, ROUTER, 6));
    CHECK_EQ(wire_be32(frame + 30), FAR);
    CHECK_EQ(frame[22], 64);
    CHECK_EQ(wire_be16(frame + 20), 0x4000); /* Don't fragment. */
    /* A private link never routes, even with a gateway. */
    setup(true, GATEWAY);
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 0, got, &count), IP_OK);
    CHECK_EQ(ip_udp_send(&st, &u, FAR, 53, "q", 1), IP_EUNREACH);
    CHECK(!take());
    /* Nor does it learn or hear hosts outside its subnet. */
    arp(1, ALL, ROUTER, 0x0b000001, (const uint8_t[6]){0}, LOCAL);
    poll();
    CHECK(!take());
    uint8_t f[100];
    ip_udp_t nine, again;
    CHECK_EQ(ip_udp_open(&st, &nine, NULL, 9, got, &count), IP_OK);
    CHECK_EQ(ip_udp_open(&st, &again, NULL, 9, got, &count), IP_EINUSE);
    wire_put(&w, f, wire_udp(f, ME, ROUTER, FAR, 1, LOCAL, 9, "x", 1));
    wire_put(&w, f, wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 9, "y", 1));
    poll();
    CHECK_EQ(count, 1);
    CHECK_EQ(last.source, REMOTE);
    /* A link that is down takes and sends nothing. */
    w.link.up = false;
    wire_put(&w, f, wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 9, "y", 1));
    poll();
    CHECK_EQ(count, 1);
    CHECK_EQ(ip_udp_send(&st, &nine, REMOTE, 9, "z", 1), IP_EUNREACH);
}

static void echo(void)
{
    setup(false, 0);
    CHECK(ip_arp_add(&st, &w.link, REMOTE, PEER));
    uint8_t icmp[64], f[200];
    icmp[0] = 8;
    icmp[1] = 0;
    wire_put16(icmp + 4, 0x1234);
    wire_put16(icmp + 6, 7);
    for (unsigned i = 8; i < sizeof icmp; ++i)
        icmp[i] = i;
    wire_put(&w, f, wire_ipv4(f, ME, PEER, REMOTE, LOCAL, 1, icmp, sizeof icmp));
    poll();
    CHECK(take());
    CHECK_EQ(frame[23], 1);
    CHECK_EQ(wire_be32(frame + 26), LOCAL);
    CHECK_EQ(wire_be32(frame + 30), REMOTE);
    const uint8_t *r = frame + 34;
    CHECK(r[0] == 0 && r[1] == 0);
    CHECK(!memcmp(r + 4, icmp + 4, sizeof icmp - 4));
    CHECK_EQ(wire_sum(r, sizeof icmp, 0), 65535);
    /* Damaged, other types, or for another address: no answer. */
    icmp[10] ^= 1;
    unsigned n = wire_ipv4(f, ME, PEER, REMOTE, LOCAL, 1, icmp, sizeof icmp);
    f[34 + 10] ^= 1; /* Breaks the ICMP checksum only. */
    wire_put(&w, f, n);
    icmp[0] = 13;
    wire_put(&w, f, wire_ipv4(f, ME, PEER, REMOTE, LOCAL, 1, icmp, sizeof icmp));
    icmp[0] = 8;
    wire_put(&w, f, wire_ipv4(f, ME, PEER, REMOTE, 0x0a0000ff, 1, icmp, sizeof icmp));
    wire_put(&w, f, wire_ipv4(f, ME, PEER, REMOTE, LOCAL, 1, icmp, 4));
    poll();
    CHECK(!take());
}

/* An ICMP error (type 11 or 3) that quotes one of our echoes: the quoted
 * datagram is an IPv4 header then the echo header with id and seq. fn may
 * damage the message before the checksum is set; with quote == false the
 * quoted part is left too short to read. */
static unsigned error_frame(uint8_t *f, uint32_t from, unsigned type, uint16_t id, uint16_t seq,
                            bool quote, void (*fn)(uint8_t *icmp))
{
    uint8_t icmp[8 + 20 + 8] = {0};
    icmp[0] = type;
    uint8_t *q = icmp + 8;
    q[0] = 0x45;
    q[9] = 1;
    wire_put32(q + 12, LOCAL);
    wire_put32(q + 16, from);
    uint8_t *e = q + 20;
    e[0] = 8;
    wire_put16(e + 4, id);
    wire_put16(e + 6, seq);
    unsigned size = quote ? sizeof icmp : 8 + 10;
    if (fn)
        fn(icmp);
    wire_put16(icmp + 2, ~wire_sum(icmp, size, 0));
    return wire_ipv4(f, ME, ROUTER, from, LOCAL, 1, icmp, size);
}

static void bad_proto(uint8_t *icmp) { icmp[8 + 9] = 17; }
static void bad_inner(uint8_t *icmp) { icmp[8 + 20] = 0; }

static void trace(void)
{
    setup(false, GATEWAY);
    CHECK(ip_arp_add(&st, &w.link, GATEWAY, ROUTER));
    unsigned hits = 0;
    ip_udp_t sock;
    CHECK_EQ(ip_echo_open(&st, &sock, &w.link, got, &hits), IP_OK);
    uint8_t payload[8] = {0xde, 0xad, 0xbe, 0xef, 1, 2, 3, 4};

    /* A chosen TTL leaves in the IP header; the plain send keeps 64. */
    CHECK_EQ(ip_echo_send_ttl(&st, &sock, FAR, 0xabcd, 1, payload, sizeof payload, 1), IP_OK);
    poll();
    CHECK(take());
    CHECK_EQ(frame[23], 1);  /* protocol ICMP */
    CHECK_EQ(frame[22], 1);  /* TTL */
    CHECK_EQ(wire_be32(frame + 30), FAR);
    CHECK_EQ(ip_echo_send(&st, &sock, FAR, 0xabcd, 2, payload, sizeof payload), IP_OK);
    poll();
    CHECK(take());
    CHECK_EQ(frame[22], 64);

    /* A Time Exceeded from the gateway names the hop and the probe. */
    uint8_t f[200];
    wire_put(&w, f, error_frame(f, GATEWAY, 11, 0xabcd, 1, true, NULL));
    poll();
    CHECK_EQ(hits, 1u);
    CHECK_EQ(last.source, GATEWAY);
    CHECK_EQ(last.icmp, 11);
    CHECK_EQ(last.source_port, 0xabcd);
    CHECK_EQ(last.destination_port, 1);
    CHECK_EQ(last.size, 0u);

    /* An off-subnet router is heard too, and Destination Unreachable. */
    wire_put(&w, f, error_frame(f, 0x09090909u, 3, 0xabcd, 9, true, NULL));
    poll();
    CHECK_EQ(hits, 2u);
    CHECK_EQ(last.source, 0x09090909u);
    CHECK_EQ(last.icmp, 3);
    CHECK_EQ(last.destination_port, 9);

    /* Too short to quote, a wrong inner protocol, a wrong inner type, and
     * a broken checksum are all dropped. */
    wire_put(&w, f, error_frame(f, GATEWAY, 11, 0xabcd, 1, false, NULL));
    wire_put(&w, f, error_frame(f, GATEWAY, 11, 0xabcd, 1, true, bad_proto));
    wire_put(&w, f, error_frame(f, GATEWAY, 11, 0xabcd, 1, true, bad_inner));
    unsigned n = error_frame(f, GATEWAY, 11, 0xabcd, 1, true, NULL);
    f[34 + 2] ^= 1; /* The ICMP checksum. */
    wire_put(&w, f, n);
    poll();
    CHECK_EQ(hits, 2u);

    /* A plain echo reply still arrives whole, with icmp zero. */
    uint8_t reply[8 + 8];
    memset(reply, 0, 8);
    wire_put16(reply + 4, 0xabcd);
    wire_put16(reply + 6, 5);
    memcpy(reply + 8, payload, 8);
    wire_put16(reply + 2, ~wire_sum(reply, sizeof reply, 0));
    wire_put(&w, f, wire_ipv4(f, ME, PEER, FAR, LOCAL, 1, reply, sizeof reply));
    poll();
    CHECK_EQ(hits, 3u);
    CHECK_EQ(last.icmp, 0);
    CHECK_EQ(last.source_port, 0xabcd);
    CHECK_EQ(last.destination_port, 5);
    CHECK_EQ(last.size, 8u);
    CHECK(!memcmp(last.data, payload, 8));
    ip_udp_close(&st, &sock);
}

/* A UDP frame with its IPv4 header changed by fn, checksums refreshed. */
static unsigned changed(uint8_t *f, void (*fn)(uint8_t *ip), bool fix)
{
    unsigned n = wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 9, "data", 4);
    fn(f + 14);
    if (fix) {
        wire_put16(f + 24, 0);
        wire_put16(f + 24, ~wire_sum(f + 14, (f[14] & 15) * 4, 0));
    }
    return n;
}

static void fragment(uint8_t *p) { wire_put16(p + 6, 0x2000); }
static void offset(uint8_t *p) { wire_put16(p + 6, 0x0010); }
static void ttl0(uint8_t *p) { p[8] = 0; }
static void loopback(uint8_t *p) { wire_put32(p + 12, 0x7f000001); }
static void multicast_source(uint8_t *p) { wire_put32(p + 12, 0xe0000001); }
static void self(uint8_t *p) { wire_put32(p + 12, LOCAL); }
static void long_total(uint8_t *p) { wire_put16(p + 2, 200); }
static void version6(uint8_t *p) { p[0] = 0x65; }
static void stranger(uint8_t *p) { wire_put32(p + 16, 0x0a000009); }
static void nothing(uint8_t *p) { (void)p; }

static void ipv4_checks(void)
{
    setup(false, 0);
    ip_udp_t u;
    unsigned count = 0;
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 9, got, &count), IP_OK);
    uint8_t f[200];
    wire_put(&w, f, changed(f, nothing, true));
    poll();
    CHECK_EQ(count, 1);
    CHECK(last.source == REMOTE && last.destination == LOCAL && last.source_port == 1 &&
          last.destination_port == 9 && last.size == 4 && !memcmp(last.data, "data", 4) &&
          last.link == &w.link);
    ip_stats_t before = st.stats;
    void (*bad[])(uint8_t *) = {fragment, offset,   ttl0,       loopback, multicast_source,
                                self,     long_total, version6, stranger};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i)
        wire_put(&w, f, changed(f, bad[i], true));
    changed(f, nothing, false);
    f[24] ^= 1; /* Header checksum. */
    wire_put(&w, f, 60);
    drain();
    CHECK_EQ(count, 1);
    CHECK_EQ(st.stats.fragments - before.fragments, 2);
    CHECK_EQ(st.stats.checksum - before.checksum, 1);
    CHECK(!take()); /* Never an ICMP error. */
    /* Options are skipped on input. */
    uint8_t u8[12];
    wire_put16(u8, 1);
    wire_put16(u8 + 2, 9);
    wire_put16(u8 + 4, 12);
    wire_put16(u8 + 6, 0);
    memcpy(u8 + 8, "opts", 4);
    uint8_t g[100] = {0};
    memcpy(g, ME, 6);
    memcpy(g + 6, PEER, 6);
    wire_put16(g + 12, 0x800);
    uint8_t *p = g + 14;
    p[0] = 0x46;
    wire_put16(p + 2, 24 + 12);
    p[8] = 64;
    p[9] = 17;
    wire_put32(p + 12, REMOTE);
    wire_put32(p + 16, LOCAL);
    p[20] = 1; /* NOP options */
    p[21] = 1;
    p[22] = 1;
    p[23] = 0;
    wire_put16(p + 10, ~wire_sum(p, 24, 0));
    memcpy(p + 24, u8, 12);
    wire_put(&w, g, 60);
    poll();
    CHECK_EQ(count, 2);
    CHECK(last.size == 4 && !memcmp(last.data, "opts", 4));
    /* Frames for other MAC addresses and from group sources are ignored. */
    wire_udp(f, (const uint8_t[6]){2, 0, 0, 0, 0, 9}, PEER, REMOTE, 1, LOCAL, 9, "x", 1);
    wire_put(&w, f, 60);
    wire_udp(f, ME, ALL, REMOTE, 1, LOCAL, 9, "x", 1);
    wire_put(&w, f, 60);
    /* Runts and giants. */
    wire_put(&w, f, 13);
    wire_put(&w, f, 20);
    poll();
    CHECK_EQ(count, 2);
}

static void udp(void)
{
    setup(false, 0);
    ip_udp_t u, bound;
    unsigned count = 0, bound_count = 0;
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 9, got, &count), IP_OK);
    uint8_t f[200];
    /* A zero checksum means none; a wrong one drops. */
    unsigned n = wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 9, "abc", 3);
    wire_put16(f + 40, 0);
    wire_put(&w, f, n);
    poll();
    CHECK_EQ(count, 1);
    n = wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 9, "abc", 3);
    f[42] ^= 1;
    wire_put(&w, f, n);
    /* The UDP length must fit inside the IP packet; less is fine. */
    n = wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 9, "abc", 3);
    wire_put16(f + 38, 12);
    wire_put(&w, f, n);
    n = wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 9, "abc", 3);
    wire_put16(f + 38, 7);
    wire_put(&w, f, n);
    poll();
    CHECK_EQ(count, 1);
    /* No socket: counted, no ICMP. */
    uint32_t unreachable = st.stats.unreachable;
    wire_put(&w, f, wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 10, "abc", 3));
    poll();
    CHECK_EQ(st.stats.unreachable, unreachable + 1);
    CHECK(!take());
    /* An unbound socket hears broadcasts too. */
    wire_put(&w, f, wire_udp(f, ALL, PEER, REMOTE, 1, IP_BROADCAST, 9, "b", 1));
    wire_put(&w, f, wire_udp(f, ALL, PEER, REMOTE, 1, 0x0a0000ff, 9, "d", 1));
    poll();
    CHECK_EQ(count, 3);
    CHECK_EQ(last.destination, 0x0a0000ff);
    /* Broadcast send from a link-bound socket. */
    CHECK_EQ(ip_udp_open(&st, &bound, &w.link, 68, got, &bound_count), IP_OK);
    CHECK_EQ(ip_udp_send(&st, &bound, IP_BROADCAST, 67, "dhcp", 4), IP_OK);
    CHECK(take());
    CHECK(!memcmp(frame, ALL, 6));
    CHECK_EQ(wire_be32(frame + 30), IP_BROADCAST);
    CHECK_EQ(wire_be16(frame + 34), 68);
    CHECK_EQ(wire_be16(frame + 36), 67);
    /* An unbound socket has no link for a broadcast. */
    CHECK_EQ(ip_udp_send(&st, &u, IP_BROADCAST, 67, "x", 1), IP_EUNREACH);
    /* Close frees the port. */
    ip_udp_close(&st, &u);
    wire_put(&w, f, wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 9, "abc", 3));
    poll();
    CHECK_EQ(count, 3);
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 9, got, &count), IP_OK);
    /* Random ports stay in the dynamic range and differ. */
    static ip_udp_t many[64];
    for (unsigned i = 0; i < 64; ++i) {
        CHECK_EQ(ip_udp_open(&st, &many[i], NULL, 0, got, &count), IP_OK);
        CHECK(many[i].port >= 49152);
        for (unsigned j = 0; j < i; ++j)
            CHECK(many[i].port != many[j].port);
    }
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 0, NULL, NULL), IP_EINVAL);
}

static void multicast(void)
{
    setup(false, 0);
    w.link.group = GROUP;
    ip_udp_t any, bound;
    unsigned any_count = 0, bound_count = 0;
    CHECK_EQ(ip_udp_open(&st, &any, NULL, 5353, got, &any_count), IP_OK);
    uint8_t f[200];
    const uint8_t mac[6] = {1, 0, 0x5e, 0, 0, 0xfb};
    /* Group traffic reaches only a socket bound to that link. */
    wire_put(&w, f, wire_udp(f, mac, PEER, REMOTE, 5353, GROUP, 5353, "m", 1));
    poll();
    CHECK_EQ(any_count, 0);
    ip_udp_close(&st, &any);
    CHECK_EQ(ip_udp_open(&st, &bound, &w.link, 5353, got, &bound_count), IP_OK);
    wire_put(&w, f, wire_udp(f, mac, PEER, REMOTE, 5353, GROUP, 5353, "m", 1));
    /* Another group, or the wrong MAC, is not ours. */
    wire_put(&w, f, wire_udp(f, (const uint8_t[6]){1, 0, 0x5e, 0, 0, 0xfc}, PEER, REMOTE,
                              5353, 0xe00000fc, 5353, "m", 1));
    wire_put(&w, f, wire_udp(f, (const uint8_t[6]){1, 0, 0x5e, 0, 0, 0xfc}, PEER, REMOTE,
                              5353, GROUP, 5353, "m", 1));
    poll();
    CHECK_EQ(bound_count, 1);
    CHECK_EQ(last.destination, GROUP);
    /* Sending to the group: mapped MAC and TTL 255 (RFC 6762). */
    CHECK_EQ(ip_udp_send(&st, &bound, GROUP, 5353, "answer", 6), IP_OK);
    CHECK(take());
    CHECK(!memcmp(frame, mac, 6));
    CHECK_EQ(frame[22], 255);
    /* Other multicast keeps TTL 64. */
    CHECK_EQ(ip_udp_send(&st, &bound, 0xe1000001, 5353, "x", 1), IP_OK);
    CHECK(take() && frame[22] == 64 && frame[3] == 0 && frame[5] == 1);
}

static void unconfigured(void)
{
    setup(false, 0);
    ip_configure(&st, &w.link, 0, 0, 0);
    ip_udp_t u;
    unsigned count = 0;
    CHECK_EQ(ip_udp_open(&st, &u, &w.link, 68, got, &count), IP_OK);
    uint8_t f[200];
    /* A DHCP server may unicast the offer to the offered address. */
    wire_put(&w, f, wire_udp(f, ME, PEER, REMOTE, 67, 0x0a000063, 68, "offer", 5));
    /* TCP and ICMP are not taken without an address. */
    wire_put(&w, f, wire_tcp(f, ME, PEER, REMOTE, 1, 0x0a000063, 80, 1, 0, 2, 1000, NULL, 0,
                              NULL, 0));
    poll();
    CHECK_EQ(count, 1);
    CHECK(!take());
    /* A source of 0.0.0.0 is fine for UDP (a DHCP client), not TCP. */
    ip_configure(&st, &w.link, LOCAL, 0xffffff00, 0);
    ip_udp_t server;
    CHECK_EQ(ip_udp_open(&st, &server, &w.link, 67, got, &count), IP_OK);
    wire_put(&w, f, wire_udp(f, ALL, PEER, 0, 68, IP_BROADCAST, 67, "discover", 8));
    wire_put(&w, f, wire_tcp(f, ME, PEER, 0, 1, LOCAL, 80, 1, 0, 2, 1000, NULL, 0, NULL, 0));
    poll();
    CHECK_EQ(count, 2);
    CHECK_EQ(last.source, 0);
    CHECK(!take());
    /* Clearing a link's address leaves its static neighbour in place. */
    CHECK(ip_arp_add(&st, &w.link, REMOTE, PEER));
    ip_configure(&st, &w.link, 0, 0, 0);
    ip_configure(&st, &w.link, LOCAL, 0xffffff00, 0);
    CHECK_EQ(ip_udp_send(&st, &server, REMOTE, 68, "x", 1), IP_OK);
    CHECK(take() && !memcmp(frame, PEER, 6));
}

static uint32_t rng = 7;

static uint32_t next_random(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void fuzz(void)
{
    setup(false, GATEWAY);
    w.link.group = GROUP;
    ip_udp_t u;
    unsigned count = 0;
    CHECK_EQ(ip_udp_open(&st, &u, &w.link, 9, got, &count), IP_OK);
    uint8_t base[4][200], f[1600];
    unsigned sizes[4];
    sizes[0] = wire_udp(base[0], ME, PEER, REMOTE, 1, LOCAL, 9, "payload", 7);
    uint8_t icmp[16] = {8};
    sizes[1] = wire_ipv4(base[1], ME, PEER, REMOTE, LOCAL, 1, icmp, sizeof icmp);
    sizes[2] = wire_tcp(base[2], ME, PEER, REMOTE, 1, LOCAL, 80, 1, 0, 2, 1000, NULL, 0, NULL, 0);
    memset(base[3], 0, 60);
    memcpy(base[3], ALL, 6);
    memcpy(base[3] + 6, PEER, 6);
    wire_put16(base[3] + 12, 0x806);
    memcpy(base[3] + 14, "\0\1\10\0\6\4\0\1", 8);
    memcpy(base[3] + 22, PEER, 6);
    wire_put32(base[3] + 28, REMOTE);
    wire_put32(base[3] + 38, LOCAL);
    sizes[3] = 60;
    for (unsigned i = 0; i < 200000; ++i) {
        unsigned k = next_random() % 4, size = sizes[k];
        memcpy(f, base[k], size);
        switch (next_random() % 4) {
        case 0:
            size = next_random() % (size + 1);
            break;
        case 1:
            for (unsigned b = 0; b < 1 + next_random() % 3; ++b)
                f[next_random() % size] ^= 1 << (next_random() % 8);
            break;
        case 2:
            size = next_random() % 1520;
            for (unsigned b = 12; b < size; ++b)
                f[b] = next_random();
            if (size > 14) {
                f[12] = 8;
                f[13] = next_random() % 2 ? 0 : 6;
            }
            break;
        default:
            /* A valid header around random contents. */
            for (unsigned b = 34; b < size; ++b)
                f[b] = next_random();
            if (k < 3) {
                wire_put16(f + 24, 0);
                wire_put16(f + 24, ~wire_sum(f + 14, 20, 0));
            }
            break;
        }
        wire_put(&w, f, size);
        if (i % 16 == 0)
            ip_udp_send(&st, &u, next_random() % 2 ? REMOTE : FAR, 9, "out", 3);
        tick(next_random() % 300);
        while (take())
            ;
    }
    /* The stack still answers. */
    arp(1, ALL, PEER, REMOTE, (const uint8_t[6]){0}, LOCAL);
    poll();
    CHECK(take() && wire_be16(frame + 20) == 2);
}

/* A layer-3 tunnel next to the wire: its network only, no ARP, no
 * broadcast, no default route, its MTU and TCP's MSS, packets handed in
 * with ip_deliver and answered at once, then taken away again. */
static void tunnel(void)
{
    static wire_t t;
    static const uint8_t TUN[6] = {2, 0, 0, 0, 0, 0x77};
    const uint32_t me = 0x0a640002, net = 0x0a640000, host = 0x0a640007; /* 10.100.0.x */
    setup(false, GATEWAY);
    wire_init(&t, TUN);
    t.link.tunnel = true;
    t.link.mtu = 1420;
    CHECK(ip_attach(&st, &t.link));
    ip_configure(&st, &t.link, me, 0xffffff00, net);
    ip_tcp_t c;
    uint8_t rx[512], tx[512], f[1600];
    ip_tcp_init(&c, rx, sizeof rx, tx, sizeof tx);
    CHECK_EQ(ip_tcp_connect(&st, &c, host, 80), IP_OK);
    CHECK(c.link == &t.link);
    poll();
    unsigned n = wire_take(&t, f);
    CHECK(n >= 58 && f[23] == 6);
    CHECK_EQ(wire_be32(f + 26), me);
    CHECK_EQ(wire_be32(f + 30), host);
    CHECK(f[54] == 2 && f[55] == 4 && wire_be16(f + 56) == 1380);
    CHECK_EQ(w.out_count, 0); /* nothing on the wire, no ARP */
    /* The peer's MSS is held to the tunnel's. */
    uint8_t synack[24] = {0};
    wire_put16(synack, 80);
    wire_put16(synack + 2, c.local_port);
    wire_put32(synack + 4, 5000);
    wire_put32(synack + 8, c.iss + 1);
    synack[12] = 6 << 4;
    synack[13] = 0x12;
    wire_put16(synack + 14, 8192);
    synack[20] = 2;
    synack[21] = 4;
    wire_put16(synack + 22, 1460);
    n = wire_ipv4(f, TUN, TUN, host, me, 6, synack, sizeof synack);
    ip_deliver(&st, &t.link, f + 14, n - 14);
    CHECK_EQ(ip_tcp_state(&c), IP_TCP_ESTABLISHED);
    CHECK_EQ(c.mss, 1380);
    /* An echo request is answered on the tunnel at once. */
    uint8_t icmp[16] = {8, 0, 0, 0, 0x12, 0x34, 0, 1};
    n = wire_ipv4(f, TUN, TUN, host, me, 1, icmp, sizeof icmp);
    unsigned before = t.out_count;
    ip_deliver(&st, &t.link, f + 14, n - 14);
    CHECK_EQ(t.out_count, before + 1);
    /* Nothing for another address, broadcast or too large. */
    n = wire_ipv4(f, TUN, TUN, host, me + 1, 1, icmp, sizeof icmp);
    ip_deliver(&st, &t.link, f + 14, n - 14);
    n = wire_ipv4(f, TUN, TUN, host, 0xffffffff, 1, icmp, sizeof icmp);
    ip_deliver(&st, &t.link, f + 14, n - 14);
    ip_deliver(&st, &t.link, f + 14, 1421);
    CHECK_EQ(t.out_count, before + 1);
    /* UDP to the tunnel stops at its MTU. Broadcast and far hosts never use it. */
    ip_udp_t u;
    unsigned count = 0;
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 0, got, &count), IP_OK);
    CHECK_EQ(ip_udp_send(&st, &u, host, 9, frame, 1393), IP_EINVAL);
    CHECK_EQ(ip_udp_send(&st, &u, host, 9, frame, 1392), IP_OK);
    CHECK_EQ(ip_udp_send(&st, &u, IP_BROADCAST, 9, "b", 1), IP_EUNREACH);
    ip_udp_t bound;
    CHECK_EQ(ip_udp_open(&st, &bound, &t.link, 0, got, &count), IP_OK);
    CHECK_EQ(ip_udp_send(&st, &bound, IP_BROADCAST, 9, "b", 1), IP_EUNREACH);
    CHECK_EQ(ip_udp_send(&st, &bound, FAR, 9, "b", 1), IP_EUNREACH);
    before = t.out_count;
    CHECK_EQ(ip_udp_send(&st, &u, FAR, 9, "f", 1), IP_AGAIN); /* ARP for the wire's gateway */
    CHECK_EQ(t.out_count, before);
    /* Zero-copy sends are the same datagram. */
    int error;
    uint8_t *space = ip_udp_space(&st, &u, host, &error);
    CHECK(space != NULL);
    if (space) {
        memcpy(space, "same", 4);
        CHECK_EQ(ip_udp_commit(&st, &u, host, 9, 4), IP_OK);
    }
    CHECK_EQ(ip_udp_send(&st, &u, host, 9, "same", 4), IP_OK);
    uint8_t a[1600], b[1600];
    while (t.out_count > 2)
        wire_take(&t, a);
    unsigned an = wire_take(&t, a), bn = wire_take(&t, b);
    CHECK(an == bn && !memcmp(a + 34, b + 34, an - 34));
    /* A /32 peer: only that host goes into the tunnel. */
    ip_configure(&st, &t.link, me, 0xffffffff, 0x0a640001);
    CHECK_EQ(ip_udp_send(&st, &u, 0x0a640001, 9, "p", 1), IP_OK);
    CHECK_EQ(t.out_count, 1);
    CHECK_EQ(ip_udp_send(&st, &u, host, 9, "p", 1), IP_AGAIN);
    CHECK_EQ(t.out_count, 1);
    /* Taken away: its connections end, its network goes back to the wire. */
    ip_configure(&st, &t.link, me, 0xffffff00, net);
    ip_detach(&st, &t.link);
    CHECK_EQ(ip_tcp_state(&c), IP_TCP_CLOSED);
    CHECK_EQ(ip_tcp_error(&c), IP_EABORTED);
    CHECK_EQ(ip_index(&st, &t.link), IP_LINKS);
    ip_udp_close(&st, &u);
    ip_udp_close(&st, &bound);
}

/* One reply, or any other ICMP message, with an identifier and a sequence number. */
static void ping_back(const uint8_t from[6], uint32_t source, uint32_t to, unsigned type, unsigned code,
                      unsigned id, unsigned sequence, const void *data, unsigned size, bool damaged)
{
    uint8_t icmp[1500], f[1600];
    icmp[0] = type;
    icmp[1] = code;
    wire_put16(icmp + 4, id);
    wire_put16(icmp + 6, sequence);
    memcpy(icmp + 8, data, size);
    unsigned n = wire_ipv4(f, ME, from, source, to, 1, icmp, size + 8);
    if (damaged)
        f[37] ^= 1; /* The ICMP checksum. */
    CHECK(wire_put(&w, f, n));
}

/* The other direction: a request of ours, and what its socket gets. */
static void ping(void)
{
    setup(false, GATEWAY);
    static wire_t cable;
    static const uint8_t PLUG[6] = {2, 0, 0, 0, 0, 0x55};
    wire_init(&cable, PLUG);
    cable.link.private = true;
    CHECK(ip_attach(&st, &cable.link));
    ip_configure(&st, &cable.link, 0xc0000201, 0xffffff00, 0); /* 192.0.2.1 */
    CHECK(ip_arp_add(&st, &w.link, REMOTE, PEER) && ip_arp_add(&st, &w.link, GATEWAY, ROUTER));
    ip_udp_t e, second, other;
    unsigned count = 0, others = 0;
    CHECK_EQ(ip_echo_open(&st, &e, NULL, got, &count), IP_EINVAL);
    CHECK_EQ(ip_echo_open(&st, &e, &w.link, NULL, &count), IP_EINVAL);
    CHECK_EQ(ip_echo_open(&st, &e, &w.link, got, &count), IP_OK);
    /* One for each link. */
    CHECK_EQ(ip_echo_open(&st, &second, &w.link, got, &others), IP_EINUSE);
    CHECK_EQ(ip_echo_open(&st, &second, &cable.link, got, &others), IP_OK);
    CHECK_EQ(ip_udp_open(&st, &other, NULL, 9, got, &others), IP_OK);

    CHECK_EQ(ip_echo_send(&st, &e, REMOTE, 0xbeef, 0x0102, "payload", 7), IP_OK);
    CHECK(take());
    CHECK(!memcmp(frame, PEER, 6) && !memcmp(frame + 6, ME, 6));
    CHECK_EQ(wire_be16(frame + 16), 20 + 8 + 7);
    CHECK_EQ(frame[23], 1);
    CHECK_EQ(wire_be32(frame + 26), LOCAL);
    CHECK_EQ(wire_be32(frame + 30), REMOTE);
    CHECK(!memcmp(frame + 34, "\10\0", 2) && !memcmp(frame + 38, "\xbe\xef\1\2payload", 11));
    /* Past the gateway for the rest of the world, but never past the link:
     * the cable's subnet is not asked for on the cable. */
    CHECK_EQ(ip_echo_send(&st, &e, FAR, 1, 1, "p", 1), IP_OK);
    CHECK(take() && !memcmp(frame, ROUTER, 6));
    CHECK_EQ(ip_echo_send(&st, &e, 0xc0000202, 1, 1, "p", 1), IP_OK);
    CHECK(take() && !memcmp(frame, ROUTER, 6));
    CHECK_EQ(cable.submitted, 0);
    CHECK_EQ(ip_echo_send(&st, &e, 0x7f000001, 1, 1, "p", 1), IP_EUNREACH);
    static uint8_t big[IP_MTU];
    CHECK_EQ(ip_echo_send(&st, &e, REMOTE, 1, 1, big, IP_MTU - 28), IP_OK);
    CHECK(take() && taken == IP_FRAME);
    CHECK_EQ(ip_echo_send(&st, &e, REMOTE, 1, 1, big, IP_MTU - 27), IP_EINVAL);
    w.busy = true;
    CHECK_EQ(ip_echo_send(&st, &e, REMOTE, 1, 1, "p", 1), IP_AGAIN);
    w.busy = false;
    CHECK(!take());

    /* The reply, with both numbers in the port fields. */
    ping_back(PEER, REMOTE, LOCAL, 0, 0, 0xbeef, 0x0102, "payload", 7, false);
    poll();
    CHECK_EQ(count, 1);
    CHECK(last.link == &w.link && last.source == REMOTE && last.destination == LOCAL);
    CHECK_EQ(last.source_port, 0xbeef);
    CHECK_EQ(last.destination_port, 0x0102);
    CHECK(last.size == 7 && !memcmp(last_data, "payload", 7));
    /* Not a damaged one, another code or type, a broadcast one, a short one. */
    uint32_t checksums = st.stats.checksum;
    ping_back(PEER, REMOTE, LOCAL, 0, 0, 1, 1, "p", 1, true);
    poll();
    CHECK_EQ(st.stats.checksum, checksums + 1);
    ping_back(PEER, REMOTE, LOCAL, 0, 1, 1, 1, "p", 1, false);
    ping_back(PEER, REMOTE, LOCAL, 3, 0, 1, 1, "p", 1, false);
    ping_back(PEER, REMOTE, LOCAL, 14, 0, 1, 1, "p", 1, false);
    ping_back(PEER, REMOTE, 0x0a0000ff, 0, 0, 1, 1, "p", 1, false);
    uint8_t f[200];
    wire_put(&w, f, wire_ipv4(f, ME, PEER, REMOTE, LOCAL, 1, "\0\0\0\0\0\0\0", 7));
    drain();
    CHECK_EQ(count, 1);
    CHECK(!take());
    /* Another link's goes to another socket. */
    wire_put(&cable, f, wire_ipv4(f, PLUG, PEER, 0xc0000202, 0xc0000201, 1, "\0\0\0\0\0\1\0\1", 8));
    poll();
    CHECK_EQ(count, 1);
    CHECK_EQ(others, 1);
    /* Port 0 is no UDP port, for one that asks for it neither. */
    uint32_t unreachable = st.stats.unreachable;
    wire_put(&w, f, wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, 0, "abc", 3));
    wire_put(&w, f, wire_udp(f, ALL, PEER, REMOTE, 0, IP_BROADCAST, 0, "abc", 3));
    drain();
    CHECK_EQ(count, 1);
    CHECK_EQ(others, 1);
    CHECK_EQ(st.stats.unreachable, unreachable + 2);
    /* Requests from outside are still answered, and not taken for replies. */
    ping_back(PEER, REMOTE, LOCAL, 8, 0, 5, 6, "hello", 5, false);
    poll();
    CHECK(take() && frame[34] == 0 && !memcmp(frame + 38, "\0\5\0\6hello", 9));
    CHECK_EQ(count, 1);
    ip_udp_close(&st, &e);
    ping_back(PEER, REMOTE, LOCAL, 0, 0, 1, 1, "p", 1, false);
    poll();
    CHECK_EQ(count, 1);
    CHECK_EQ(ip_echo_open(&st, &e, &w.link, got, &count), IP_OK);
    ip_udp_close(&st, &e);
    ip_udp_close(&st, &second);
    ip_udp_close(&st, &other);
}

static void neighbour(void)
{
    setup(false, GATEWAY);
    uint8_t mac[6] = {0};
    ip_udp_t u;
    unsigned count = 0;
    CHECK_EQ(ip_udp_open(&st, &u, NULL, 5000, got, &count), IP_OK);
    CHECK(!ip_neighbour(&st, &w.link, REMOTE, mac));
    CHECK(!take()); /* Nobody is asked. */
    CHECK_EQ(ip_udp_send(&st, &u, REMOTE, 9, "x", 1), IP_AGAIN);
    CHECK(!ip_neighbour(&st, &w.link, REMOTE, mac)); /* Asked, no answer yet. */
    arp(2, ME, PEER, REMOTE, ME, LOCAL);
    arp(1, ALL, PEER, FAR, (const uint8_t[6]){0}, LOCAL); /* Learned, but no neighbour. */
    poll();
    CHECK(ip_neighbour(&st, &w.link, REMOTE, mac) && !memcmp(mac, PEER, 6));
    CHECK(!ip_neighbour(&st, &w.link, FAR, mac));
    CHECK(!ip_neighbour(&st, &w.link, GATEWAY, mac));
    wire_t none;
    wire_init(&none, ME);
    CHECK(!ip_neighbour(&st, &none.link, REMOTE, mac));
    tick(300000);
    CHECK(!ip_neighbour(&st, &w.link, REMOTE, mac));
    CHECK(ip_way(&st, REMOTE) == &w.link && ip_way(&st, FAR) == &w.link);
    CHECK(!ip_way(&st, IP_BROADCAST) && !ip_way(&st, 0x7f000001));
    w.link.up = false;
    CHECK(!ip_way(&st, REMOTE));
    ip_udp_close(&st, &u);
}

/* Sockets in memory that somebody else gets, first, last and side by side. */
static void forget(void)
{
    setup(false, 0);
    unsigned count = 0;
    ip_udp_t before, after, *lent = malloc(3 * sizeof *lent);
    CHECK_EQ(ip_udp_open(&st, &lent[0], NULL, 100, got, &count), IP_OK);
    CHECK_EQ(ip_udp_open(&st, &before, NULL, 101, got, &count), IP_OK);
    CHECK_EQ(ip_udp_open(&st, &lent[1], NULL, 102, got, &count), IP_OK);
    CHECK_EQ(ip_echo_open(&st, &lent[2], &w.link, got, &count), IP_OK);
    CHECK_EQ(ip_udp_open(&st, &after, NULL, 103, got, &count), IP_OK);
    ip_udp_forget(&st, lent, 2 * sizeof *lent); /* The third is not in it. */
    CHECK(st.udp == &after && after.next == &lent[2] && lent[2].next == &before && !before.next);
    ip_udp_forget(&st, lent + 2, sizeof *lent);
    free(lent);
    uint8_t f[100];
    for (unsigned port = 100; port < 104; ++port)
        wire_put(&w, f, wire_udp(f, ME, PEER, REMOTE, 1, LOCAL, port, "abc", 3));
    ping_back(PEER, REMOTE, LOCAL, 0, 0, 1, 1, "p", 1, false);
    drain();
    CHECK_EQ(count, 2);
    ip_udp_forget(&st, &before, 0);
    CHECK(st.udp == &after && after.next == &before);
    ip_udp_close(&st, &before);
    ip_udp_close(&st, &after);
}

int main(void)
{
    checksum();
    arp_answers();
    arp_resolution();
    routing();
    echo();
    ping();
    trace();
    neighbour();
    forget();
    ipv4_checks();
    udp();
    multicast();
    tunnel();
    unconfigured();
    fuzz();
    if (!test_failures)
        puts("Ethernet, ARP, IPv4, ICMP echo and UDP checks pass");
    TEST_END();
}
