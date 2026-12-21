/* The DHCP client against a simulated server on a virtual link. */
#include "ip_wire.h"
#include "../ip/dhcp.h"
#include "test.h"

static const uint8_t DEVICE[6] = {2, 0, 0, 0, 0, 1}, SERVER_MAC[6] = {2, 0, 0, 0, 0, 2};
static const uint8_t ALL[6] = {255, 255, 255, 255, 255, 255};
#define SERVER 0x0a000001u /* 10.0.0.1 */
#define ROUTER 0x0a0000feu
#define OFFERED 0x0a00000fu
#define MASK 0xffffff00u

static ip_stack_t stack;
static wire_t wire;
static dhcp_t dhcp;
static uint32_t now;
static uint64_t seed = 0x9e3779b97f4a7c15u;

static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (uint32_t)seed;
}

typedef struct {
    uint8_t frame[WIRE_SIZE];
    unsigned size;
    uint32_t src, dst;
    const uint8_t *msg;
    unsigned len, type;
} sent_t;

static const uint8_t *option(const uint8_t *m, unsigned len, unsigned code, unsigned *size)
{
    for (unsigned i = 240; i < len;) {
        unsigned c = m[i++];
        if (c == 0)
            continue;
        if (c == 255 || i >= len)
            break;
        unsigned n = m[i++];
        if (code == c) {
            *size = n;
            return m + i;
        }
        i += n;
    }
    return NULL;
}

static void poll(void)
{
    ip_input(&stack, now);
    dhcp_step(&dhcp, now);
    ip_output(&stack, now);
}

static void start(void)
{
    uint8_t key[32] = {1, 2, 3};
    ip_init(&stack, key, now);
    wire_init(&wire, DEVICE);
    ip_attach(&stack, &wire.link);
    CHECK_EQ(dhcp_start(&dhcp, &stack, &wire.link, now), IP_OK);
}

/* Answer ARP for the server and return the next DHCP message, if any. */
static bool next(sent_t *s)
{
    while ((s->size = wire_take(&wire, s->frame))) {
        uint8_t *f = s->frame;
        CHECK(wire_valid(f, s->size));
        if (wire_be16(f + 12) == 0x806) {
            if (f[21] == 1 && wire_be32(f + 38) == SERVER) {
                uint8_t r[60] = {0};
                memcpy(r, f + 6, 6);
                memcpy(r + 6, SERVER_MAC, 6);
                memcpy(r + 12, "\x08\x06\0\1\x08\0\6\4\0\2", 10);
                memcpy(r + 22, SERVER_MAC, 6);
                wire_put32(r + 28, SERVER);
                memcpy(r + 32, f + 22, 10);
                wire_put(&wire, r, 60);
            }
            continue;
        }
        if (f[23] != 17 || wire_be16(f + 36) != 67)
            continue;
        CHECK_EQ(wire_be16(f + 34), 68);
        s->src = wire_be32(f + 26);
        s->dst = wire_be32(f + 30);
        s->msg = f + 42;
        s->len = wire_be16(f + 38) - 8;
        unsigned n = 0;
        const uint8_t *t = option(s->msg, s->len, 53, &n);
        s->type = t && n == 1 ? *t : 0;
        return true;
    }
    return false;
}

/* Run the clock in steps until a DHCP message leaves. */
static bool wait_for(sent_t *s, uint32_t limit, uint32_t step)
{
    for (uint32_t spent = 0; spent <= limit; spent += step) {
        poll();
        if (next(s))
            return true;
        now += step;
    }
    return false;
}

typedef struct {
    unsigned type;
    uint32_t yiaddr, server, lease;
    const uint8_t *extra;
    unsigned extra_size;
    bool no_mask, no_lease;
    uint32_t xid;
    uint8_t chaddr[6];
    uint32_t to;
    unsigned port;
} reply_t;

static unsigned build(uint8_t *m, const reply_t *r)
{
    memset(m, 0, 300);
    m[0] = 2;
    m[1] = 1;
    m[2] = 6;
    wire_put32(m + 4, r->xid ? r->xid : dhcp.xid);
    wire_put32(m + 16, r->yiaddr);
    memcpy(m + 28, r->chaddr[0] ? r->chaddr : DEVICE, 6);
    memcpy(m + 236, "\x63\x82\x53\x63", 4);
    uint8_t *o = m + 240;
    *o++ = 53, *o++ = 1, *o++ = r->type;
    if (r->server)
        *o++ = 54, *o++ = 4, wire_put32(o, r->server), o += 4;
    if (!r->no_mask)
        *o++ = 1, *o++ = 4, wire_put32(o, MASK), o += 4;
    if (!r->no_lease)
        *o++ = 51, *o++ = 4, wire_put32(o, r->lease ? r->lease : 3600), o += 4;
    if (r->extra_size)
        memcpy(o, r->extra, r->extra_size);
    o += r->extra_size;
    *o++ = 255;
    return 300;
}

static void answer(const reply_t *r)
{
    uint8_t m[300], f[WIRE_SIZE];
    unsigned size = build(m, r);
    unsigned n = wire_udp(f, DEVICE, SERVER_MAC, SERVER, 67, r->to ? r->to : OFFERED,
                          r->port ? r->port : 68, m, size);
    wire_put(&wire, f, n);
    poll();
}

static const uint8_t ROUTES[] = {3, 8, 10, 0, 0, 254, 10, 0, 0, 253,
                                 6, 12, 10, 0, 0, 53, 0, 0, 0, 0, 10, 0, 0, 54};

static void bound(void)
{
    sent_t s;
    start();
    CHECK(next(&s));
    answer(&(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER, .extra = ROUTES,
                      .extra_size = sizeof ROUTES});
    CHECK(next(&s));
    answer(&(reply_t){.type = 5, .yiaddr = OFFERED, .server = SERVER, .extra = ROUTES,
                      .extra_size = sizeof ROUTES});
    CHECK_EQ(dhcp.state, DHCP_BOUND);
    dhcp.changed = false;
}

static void exchange(void)
{
    sent_t s;
    start();
    CHECK(next(&s));
    CHECK_EQ(s.type, 1);
    CHECK(!memcmp(s.frame, ALL, 6));
    CHECK_EQ(s.src, 0);
    CHECK_EQ(s.dst, 0xffffffffu);
    CHECK_EQ(s.msg[0], 1);
    CHECK(!memcmp(s.msg + 28, DEVICE, 6));
    unsigned n;
    const uint8_t *id = option(s.msg, s.len, 61, &n);
    CHECK(id && n == 7 && id[0] == 1 && !memcmp(id + 1, DEVICE, 6));
    CHECK(option(s.msg, s.len, 55, &n) != NULL);
    CHECK(s.len >= 300);
    uint32_t xid = wire_be32(s.msg + 4);

    /* Offers for someone else, or from another exchange, change nothing. */
    reply_t offer = {.type = 2, .yiaddr = OFFERED, .server = SERVER, .extra = ROUTES,
                     .extra_size = sizeof ROUTES};
    reply_t wrong = offer;
    wrong.xid = xid + 1;
    answer(&wrong);
    wrong = offer;
    memcpy(wrong.chaddr, "\2\0\0\0\0\11", 6);
    answer(&wrong);
    wrong = offer;
    wrong.port = 69;
    answer(&wrong);
    wrong = offer;
    wrong.server = 0; /* An offer needs a server identifier. */
    answer(&wrong);
    CHECK_EQ(dhcp.state, DHCP_SELECTING);
    CHECK(!next(&s));

    answer(&offer);
    CHECK_EQ(dhcp.state, DHCP_REQUESTING);
    CHECK(next(&s));
    CHECK_EQ(s.type, 3);
    CHECK_EQ(wire_be32(s.msg + 4), xid);
    CHECK_EQ(s.dst, 0xffffffffu);
    const uint8_t *ask = option(s.msg, s.len, 50, &n);
    CHECK(ask && n == 4 && wire_be32(ask) == OFFERED);
    const uint8_t *sid = option(s.msg, s.len, 54, &n);
    CHECK(sid && n == 4 && wire_be32(sid) == SERVER);
    CHECK_EQ(wire.link.address, 0);

    reply_t ack = offer;
    ack.type = 5;
    ack.server = SERVER + 5; /* Another server's ACK is ignored. */
    answer(&ack);
    CHECK_EQ(dhcp.state, DHCP_REQUESTING);
    ack.server = SERVER;
    answer(&ack);
    CHECK_EQ(dhcp.state, DHCP_BOUND);
    CHECK_EQ(wire.link.address, OFFERED);
    CHECK_EQ(wire.link.mask, MASK);
    CHECK_EQ(wire.link.gateway, ROUTER);
    CHECK_EQ(dhcp.router, ROUTER);
    CHECK_EQ(dhcp.dns[0], 0x0a000035u);
    CHECK_EQ(dhcp.dns[1], 0x0a000036u); /* The zero address is skipped. */
    CHECK_EQ(dhcp.lease, 3600);
    CHECK_EQ(dhcp.t1, 1800);
    CHECK_EQ(dhcp.t2, 3150);
    CHECK(dhcp.changed);
    dhcp_stop(&dhcp);
    CHECK_EQ(wire.link.address, 0);
    CHECK_EQ(stack.udp, NULL);
}

static void retransmit(void)
{
    sent_t s;
    now = 1000;
    start();
    CHECK(next(&s));
    uint32_t last = now, xid = dhcp.xid;
    static const uint32_t gaps[] = {4000, 8000, 16000, 32000, 64000, 64000};
    for (unsigned i = 0; i < 6; ++i) {
        CHECK(wait_for(&s, 70000, 10));
        CHECK_EQ(s.type, 1);
        uint32_t gap = now - last;
        CHECK(gap >= gaps[i] - 1000 && gap <= gaps[i] + 1010);
        last = now;
    }
    CHECK_EQ(dhcp.xid, xid);
    /* An unanswered REQUEST goes back to DISCOVER with a new xid. */
    answer(&(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER});
    CHECK(next(&s) && s.type == 3);
    unsigned requests = 1;
    while (wait_for(&s, 70000, 10) && s.type == 3)
        ++requests;
    CHECK_EQ(requests, 4);
    CHECK_EQ(s.type, 1);
    CHECK(dhcp.xid != xid);
    dhcp_stop(&dhcp);
}

static void nak(void)
{
    sent_t s;
    start();
    CHECK(next(&s));
    answer(&(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER});
    CHECK(next(&s));
    answer(&(reply_t){.type = 6, .server = SERVER, .no_mask = true, .no_lease = true});
    CHECK_EQ(dhcp.state, DHCP_SELECTING);
    CHECK(next(&s) && s.type == 1);
    CHECK_EQ(wire.link.address, 0);
    dhcp_stop(&dhcp);
}

static void renew_and_rebind(void)
{
    sent_t s;
    now = 5000;
    bound();
    uint32_t begun = now;
    /* Nothing until T1, then a unicast REQUEST to the server. */
    CHECK(!wait_for(&s, 1799000, 1000));
    CHECK(wait_for(&s, 2000, 10));
    CHECK_EQ(dhcp.state, DHCP_RENEWING);
    CHECK_EQ(s.type, 3);
    CHECK_EQ(s.dst, SERVER);
    CHECK_EQ(s.src, OFFERED);
    CHECK_EQ(wire_be32(s.msg + 12), OFFERED);
    CHECK(!memcmp(s.frame, SERVER_MAC, 6));
    unsigned n;
    CHECK(!option(s.msg, s.len, 50, &n) && !option(s.msg, s.len, 54, &n));
    CHECK(now - begun >= 1800000 && now - begun <= 1801010);
    /* Retries wait half the time to T2: 675 s, then 337 s... at least 60 s. */
    uint32_t t = now;
    CHECK(wait_for(&s, 700000, 1000) && s.type == 3 && s.dst == SERVER);
    CHECK(now - t >= 674000 && now - t <= 676000);
    t = now;
    CHECK(wait_for(&s, 700000, 1000) && s.type == 3);
    CHECK(now - t >= 336000 && now - t <= 339000);
    /* At T2 the REQUEST is broadcast. */
    while (wait_for(&s, 700000, 1000) && s.dst == SERVER)
        ;
    CHECK_EQ(dhcp.state, DHCP_REBINDING);
    CHECK_EQ(s.dst, 0xffffffffu);
    CHECK_EQ(wire_be32(s.msg + 12), OFFERED);
    CHECK(now - begun >= 3150000 && now - begun <= 3151010);
    /* Any server may answer while rebinding. */
    answer(&(reply_t){.type = 5, .yiaddr = OFFERED, .server = SERVER + 1, .lease = 7200});
    CHECK_EQ(dhcp.state, DHCP_BOUND);
    CHECK_EQ(dhcp.server, SERVER + 1);
    CHECK_EQ(dhcp.lease, 7200);
    CHECK_EQ(dhcp.held, 0);
    CHECK_EQ(wire.link.address, OFFERED);
    CHECK(dhcp.changed); /* No router or DNS server any more. */
    dhcp_stop(&dhcp);

    /* A NAK while renewing drops the address at once. */
    bound();
    now += 1800000;
    CHECK(wait_for(&s, 2000, 10) && dhcp.state == DHCP_RENEWING);
    answer(&(reply_t){.type = 6, .server = SERVER, .no_mask = true, .no_lease = true,
                      .to = OFFERED});
    CHECK_EQ(dhcp.state, DHCP_SELECTING);
    CHECK_EQ(wire.link.address, 0);
    CHECK(dhcp.changed);
    CHECK(next(&s) && s.type == 1);
    dhcp_stop(&dhcp);

    /* Without answers the lease ends and the address goes. */
    bound();
    begun = now;
    while (dhcp.state != DHCP_SELECTING && now - begun < 4000000) {
        now += 1000;
        poll();
        while (next(&s))
            ;
    }
    CHECK(now - begun >= 3600000 && now - begun <= 3601000);
    CHECK_EQ(wire.link.address, 0);
    CHECK(dhcp.changed);
    dhcp_stop(&dhcp);
}

static void long_lease(void)
{
    sent_t s;
    start();
    CHECK(next(&s));
    answer(&(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER});
    CHECK(next(&s));
    /* 115 days: far beyond 2^31 milliseconds. */
    answer(&(reply_t){.type = 5, .yiaddr = OFFERED, .server = SERVER, .lease = 10000000});
    CHECK_EQ(dhcp.t1, 5000000);
    uint64_t spent = 0;
    while (spent < UINT64_C(4999990000)) {
        now += 1000000000u > UINT64_C(4999990000) - spent ? (uint32_t)(UINT64_C(4999990000) - spent)
                                                         : 1000000000u;
        spent = spent + 1000000000u > UINT64_C(4999990000) ? UINT64_C(4999990000) : spent + 1000000000u;
        poll();
        CHECK(!next(&s));
    }
    CHECK_EQ(dhcp.state, DHCP_BOUND);
    CHECK(wait_for(&s, 20000, 1000) && s.type == 3 && dhcp.state == DHCP_RENEWING);
    dhcp_stop(&dhcp);

    /* An infinite lease never renews. */
    start();
    CHECK(next(&s));
    answer(&(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER});
    CHECK(next(&s));
    answer(&(reply_t){.type = 5, .yiaddr = OFFERED, .server = SERVER, .lease = 0xffffffffu});
    for (unsigned i = 0; i < 20; ++i) {
        now += 2000000000u;
        poll();
        CHECK(!next(&s));
    }
    CHECK_EQ(dhcp.state, DHCP_BOUND);
    CHECK_EQ(wire.link.address, OFFERED);
    dhcp_stop(&dhcp);
}

static void timers_and_overload(void)
{
    sent_t s;
    /* T1 and T2 from the server when they make sense. */
    static const uint8_t times[] = {58, 4, 0, 0, 0, 100, 59, 4, 0, 0, 0, 200};
    static const uint8_t silly[] = {58, 4, 0, 0, 0, 200, 59, 4, 0, 0, 0, 100};
    for (unsigned i = 0; i < 2; ++i) {
        start();
        CHECK(next(&s));
        answer(&(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER});
        CHECK(next(&s));
        answer(&(reply_t){.type = 5, .yiaddr = OFFERED, .server = SERVER, .lease = 1000,
                          .extra = i ? silly : times, .extra_size = sizeof times});
        CHECK_EQ(dhcp.t1, i ? 200 : 100); /* A sane T1 alone is kept. */
        CHECK_EQ(dhcp.t2, i ? 875 : 200);
        dhcp_stop(&dhcp);
    }

    /* Option 52: the router is in the file field, DNS in sname. */
    start();
    CHECK(next(&s));
    uint8_t m[300], f[WIRE_SIZE];
    static const uint8_t overload[] = {52, 1, 3};
    build(m, &(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER, .extra = overload,
                        .extra_size = 3});
    unsigned n = wire_udp(f, DEVICE, SERVER_MAC, SERVER, 67, OFFERED, 68, m, 300);
    wire_put(&wire, f, n);
    poll();
    CHECK(next(&s));
    build(m, &(reply_t){.type = 5, .yiaddr = OFFERED, .server = SERVER, .extra = overload,
                        .extra_size = 3});
    memcpy(m + 108, "\3\4\x0a\0\0\xfe\xff", 7);
    memcpy(m + 44, "\0\6\4\x0a\0\0\x35\xff", 8);
    n = wire_udp(f, DEVICE, SERVER_MAC, SERVER, 67, OFFERED, 68, m, 300);
    wire_put(&wire, f, n);
    poll();
    CHECK_EQ(dhcp.state, DHCP_BOUND);
    CHECK_EQ(dhcp.router, ROUTER);
    CHECK_EQ(dhcp.dns[0], 0x0a000035u);
    dhcp_stop(&dhcp);
}

static void bad_leases(void)
{
    static const uint8_t holes[] = {1, 4, 255, 0, 255, 0};
    static const uint8_t far_router[] = {3, 4, 192, 168, 1, 1};
    reply_t cases[] = {
        {.type = 5, .yiaddr = 0, .server = SERVER},
        {.type = 5, .yiaddr = OFFERED, .server = SERVER, .no_lease = true},
        {.type = 5, .yiaddr = 0x0a0000ffu, .server = SERVER},
        {.type = 5, .yiaddr = 0x7f000001u, .server = SERVER},
        {.type = 5, .yiaddr = 0xe0000001u, .server = SERVER},
        {.type = 5, .yiaddr = OFFERED + 1, .server = SERVER},
        {.type = 5, .yiaddr = OFFERED, .server = SERVER, .no_mask = true, .extra = holes,
         .extra_size = sizeof holes},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        sent_t s;
        start();
        CHECK(next(&s));
        answer(&(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER});
        CHECK(next(&s));
        answer(&cases[i]);
        CHECK_EQ(dhcp.state, DHCP_REQUESTING);
        CHECK_EQ(wire.link.address, 0);
        dhcp_stop(&dhcp);
    }
    /* A router off the subnet is not used. */
    sent_t s;
    start();
    CHECK(next(&s));
    answer(&(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER});
    CHECK(next(&s));
    answer(&(reply_t){.type = 5, .yiaddr = OFFERED, .server = SERVER, .extra = far_router,
                      .extra_size = sizeof far_router});
    CHECK_EQ(dhcp.state, DHCP_BOUND);
    CHECK_EQ(wire.link.gateway, 0);
    dhcp_stop(&dhcp);
}

/* Truncated, corrupted and random replies in every state. */
static void robustness(void)
{
    unsigned bound_count = 0;
    for (unsigned round = 0; round < 3000; ++round) {
        sent_t s;
        unsigned phase = round % 3;
        if (phase == 2)
            bound();
        else
            start();
        if (phase == 1) {
            CHECK(next(&s));
            answer(&(reply_t){.type = 2, .yiaddr = OFFERED, .server = SERVER});
        }
        while (next(&s))
            ;
        uint8_t m[300], f[WIRE_SIZE];
        reply_t r = {.type = 1 + rnd() % 7, .yiaddr = rnd() % 4 ? OFFERED : rnd(),
                     .server = rnd() % 3 ? SERVER : rnd(), .lease = rnd()};
        unsigned size = build(m, &r);
        unsigned mode = rnd() % 4;
        if (mode == 0) {
            size = rnd() % 300;
        } else if (mode == 1) {
            for (unsigned k = 1 + rnd() % 8; k; --k)
                m[rnd() % 300] = rnd();
        } else if (mode == 2) {
            for (unsigned k = 240; k < 300; ++k)
                m[k] = rnd();
        } else {
            for (unsigned k = 0; k < 300; ++k)
                m[k] = rnd();
        }
        unsigned n = wire_udp(f, DEVICE, SERVER_MAC, SERVER, 67, OFFERED, 68, m, size);
        wire_put(&wire, f, n);
        poll();
        now += rnd() % 5000;
        poll();
        uint32_t a = wire.link.address;
        /* Only a valid lease for a sane address may ever be in use. */
        if (a) {
            ++bound_count;
            CHECK((a >> 24) && (a >> 24) != 127 && (a >> 24) < 224);
            CHECK(wire.link.mask && !(~wire.link.mask & (~wire.link.mask + 1)));
            CHECK(dhcp.lease != 0);
            CHECK(dhcp.state >= DHCP_BOUND);
        }
        dhcp_stop(&dhcp);
        CHECK_EQ(stack.udp, NULL);
    }
    CHECK(bound_count > 0);
}

int main(void)
{
    exchange();
    retransmit();
    nak();
    renew_and_rebind();
    long_lease();
    timers_and_overload();
    bad_leases();
    robustness();
    if (!test_failures)
        puts("DHCP client passes");
    TEST_END();
}
