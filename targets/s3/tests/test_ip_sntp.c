/* The SNTP client against a simulated server on a virtual link. */
#include "ip_wire.h"
#include "../ip/sntp.h"
#include "test.h"

static const uint8_t DEVICE[6] = {2, 0, 0, 0, 0, 1}, SERVER_MAC[6] = {2, 0, 0, 0, 0, 2};
#define HOST 0x0a00000fu
#define SERVER 0x0a00007bu
/* 2026-12-21 00:00:00 UTC in NTP seconds, and as Unix seconds. */
#define NTP_NOW 4006800000u
#define UNIX_NOW INT64_C(1797811200)

static ip_stack_t stack;
static wire_t wire;
static sntp_t sntp;
static uint32_t now = 5000;
static unsigned calls;
static int64_t set_to;
static uint64_t seed = 0x13198a2e03707344u;

static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (uint32_t)seed;
}

static void setter(void *context, int64_t utc_us)
{
    CHECK(context == &calls);
    ++calls;
    set_to = utc_us;
}

static void begin(void)
{
    uint8_t key[32] = {9};
    ip_init(&stack, key, now);
    wire_init(&wire, DEVICE);
    ip_attach(&stack, &wire.link);
    ip_configure(&stack, &wire.link, HOST, 0xffffff00u, 0);
    ip_arp_add(&stack, &wire.link, SERVER, SERVER_MAC);
    calls = 0;
    CHECK_EQ(sntp_start(&sntp, &stack, SERVER, setter, &calls, now), IP_AGAIN);
}

static int step(void)
{
    ip_input(&stack, now);
    int r = sntp_step(&sntp, now);
    ip_output(&stack, now);
    return r;
}

typedef struct {
    unsigned port;
    uint8_t nonce[8];
} request_t;

static bool requested(request_t *q)
{
    uint8_t f[WIRE_SIZE];
    unsigned size;
    while ((size = wire_take(&wire, f))) {
        CHECK(wire_valid(f, size));
        if (wire_be16(f + 12) != 0x800 || f[23] != 17)
            continue;
        CHECK_EQ(wire_be32(f + 30), SERVER);
        CHECK_EQ(wire_be16(f + 36), 123);
        CHECK_EQ(wire_be16(f + 38), 8 + 48);
        const uint8_t *p = f + 42;
        CHECK_EQ(p[0], 0x23); /* LI 0, VN 4, mode 3. */
        for (unsigned i = 1; i < 40; ++i)
            CHECK_EQ(p[i], 0);
        q->port = wire_be16(f + 34);
        memcpy(q->nonce, p + 40, 8);
        CHECK(q->nonce[0] & 0x80);
        return true;
    }
    return false;
}

typedef struct {
    uint8_t p[64];
    unsigned size;
} reply_t;

/* A good reply: received at t2, sent at t3 (NTP seconds and fraction). */
static void good(reply_t *r, const request_t *q, uint32_t s2, uint32_t f2, uint32_t s3, uint32_t f3)
{
    memset(r->p, 0, sizeof r->p);
    r->size = 48;
    r->p[0] = 0 << 6 | 4 << 3 | 4;
    r->p[1] = 2;
    r->p[2] = 6;
    r->p[3] = 0xec;
    memcpy(r->p + 12, "GPS\0", 4);
    wire_put32(r->p + 16, s2 - 60);
    memcpy(r->p + 24, q->nonce, 8);
    wire_put32(r->p + 32, s2);
    wire_put32(r->p + 36, f2);
    wire_put32(r->p + 40, s3);
    wire_put32(r->p + 44, f3);
}

static void send_reply(const reply_t *r, uint32_t from, unsigned sport, unsigned dport)
{
    uint8_t f[WIRE_SIZE];
    wire_put(&wire, f, wire_udp(f, DEVICE, SERVER_MAC, from, sport, HOST, dport, r->p, r->size));
}

static void vectors(void)
{
    /* RFC 4330 3: the NTP epoch is 2208988800 s before the Unix one. */
    CHECK_EQ(sntp_unix_us(2208988800u, 0), 0);
    CHECK_EQ(sntp_unix_us(NTP_NOW, 0), UNIX_NOW * 1000000);
    CHECK_EQ(sntp_unix_us(NTP_NOW, 0x80000000u), UNIX_NOW * 1000000 + 500000);
    CHECK_EQ(sntp_unix_us(NTP_NOW, 0xffffffffu), UNIX_NOW * 1000000 + 999999);
    CHECK_EQ(sntp_unix_us(NTP_NOW, 0x10c6f7a1u), UNIX_NOW * 1000000 + 65536);
    /* Top bit set: 1968 to 2036. Clear: from 2036-02-07 06:28:16 on. */
    CHECK_EQ(sntp_unix_us(0x80000000u, 0), (INT64_C(0x80000000) - 2208988800) * 1000000);
    CHECK_EQ(sntp_unix_us(0xffffffffu, 0), INT64_C(2085978495) * 1000000);
    CHECK_EQ(sntp_unix_us(0, 0), INT64_C(2085978496) * 1000000);
    CHECK_EQ(sntp_unix_us(0x7fffffffu, 0), (INT64_C(2085978496) + 0x7fffffff) * 1000000);
}

static void exact(void)
{
    begin();
    request_t q;
    step();
    CHECK(requested(&q));
    CHECK(q.port >= 49152);
    /* 40 ms on the wire, 10 ms inside the server. */
    now += 40;
    reply_t r;
    good(&r, &q, NTP_NOW, 0x80000000u, NTP_NOW, 0x828f5c29u); /* .51 s */
    send_reply(&r, SERVER, 123, q.port);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(calls, 1);
    CHECK_EQ(set_to, UNIX_NOW * 1000000 + 510000 + 15000);
    CHECK_EQ(sntp.utc_us, set_to);
    CHECK_EQ(stack.udp, NULL);
    /* Nothing after the end. */
    send_reply(&r, SERVER, 123, q.port);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(calls, 1);

    /* Without a receive time, t2 is taken as t3. */
    begin();
    step();
    CHECK(requested(&q));
    now += 100;
    good(&r, &q, 0, 0, NTP_NOW, 0);
    send_reply(&r, SERVER, 123, q.port);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(set_to, UNIX_NOW * 1000000 + 50000);

    /* A server delay longer than the round trip adds nothing. */
    begin();
    step();
    CHECK(requested(&q));
    now += 2;
    good(&r, &q, NTP_NOW, 0, NTP_NOW + 1, 0);
    send_reply(&r, SERVER, 123, q.port);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(set_to, (UNIX_NOW + 1) * 1000000);

    /* Era 1: a server in 2040. */
    begin();
    step();
    CHECK(requested(&q));
    good(&r, &q, 126230400u, 0, 126230400u, 0);
    send_reply(&r, SERVER, 123, q.port);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(set_to, (INT64_C(2085978496) + 126230400) * 1000000);
}

static void rejected(void)
{
    enum { COUNT = 16 };
    for (unsigned c = 0; c < COUNT; ++c) {
        begin();
        request_t q;
        step();
        CHECK(requested(&q));
        reply_t r;
        good(&r, &q, NTP_NOW, 0, NTP_NOW, 0);
        uint32_t from = SERVER;
        unsigned sport = 123, dport = q.port;
        switch (c) {
        case 0: from = SERVER + 1; break;
        case 1: sport = 124; break;
        case 2: dport = q.port ^ 1; break;
        case 3: r.size = 47; break;
        case 4: r.p[0] = 4 << 3 | 3; break;     /* Mode 3. */
        case 5: r.p[0] = 4 << 3 | 5; break;     /* Broadcast. */
        case 6: r.p[0] = 0 << 3 | 4; break;     /* VN 0. */
        case 7: r.p[0] = 5 << 3 | 4; break;     /* VN 5. */
        case 8: r.p[0] = 3 << 6 | 4 << 3 | 4; break; /* Unsynchronised. */
        case 9: r.p[1] = 16; break;
        case 10: memset(r.p + 40, 0, 8); break;
        case 11: r.p[31] ^= 1; break;           /* Not our nonce. */
        case 12: memset(r.p + 24, 0, 8); break;
        case 13: wire_put32(r.p + 32, NTP_NOW + 1); break; /* Received after sent. */
        case 14: /* 2023: before the floor. */
            wire_put32(r.p + 32, 3912710400u);
            wire_put32(r.p + 40, 3912710400u);
            break;
        case 15: r.p[1] = 0; memcpy(r.p + 12, "RATE", 4); break; /* Kiss-o'-death. */
        }
        send_reply(&r, from, sport, dport);
        int result = step();
        CHECK_EQ(calls, 0);
        if (c == 15) {
            CHECK_EQ(result, SNTP_EKISS);
            CHECK_EQ(stack.udp, NULL);
            continue;
        }
        CHECK_EQ(result, IP_AGAIN);
        /* The good reply still works afterwards. */
        good(&r, &q, NTP_NOW, 0, NTP_NOW, 0);
        send_reply(&r, SERVER, 123, q.port);
        CHECK_EQ(step(), IP_OK);
        CHECK_EQ(calls, 1);
        CHECK_EQ(set_to, UNIX_NOW * 1000000);
    }
    /* Versions 1 to 3 are accepted. */
    for (unsigned v = 1; v <= 3; ++v) {
        begin();
        request_t q;
        step();
        CHECK(requested(&q));
        reply_t r;
        good(&r, &q, NTP_NOW, 0, NTP_NOW, 0);
        r.p[0] = v << 3 | 4;
        send_reply(&r, SERVER, 123, q.port);
        CHECK_EQ(step(), IP_OK);
    }
    CHECK_EQ(sntp_start(&sntp, &stack, 0, setter, &calls, now), IP_EINVAL);
}

static void retries(void)
{
    begin();
    uint32_t begun = now;
    request_t q[4];
    unsigned n = 0;
    static const uint32_t at[] = {0, 2000, 6000};
    int result;
    while ((result = step()) == IP_AGAIN) {
        while (n < 4 && requested(&q[n])) {
            CHECK_EQ(now - begun, at[n]);
            if (n)
                CHECK(memcmp(q[n].nonce, q[n - 1].nonce, 8));
            ++n;
        }
        now += 10;
    }
    CHECK_EQ(n, 3);
    CHECK_EQ(result, IP_ETIMEDOUT);
    CHECK_EQ(now - begun, 14000);
    CHECK_EQ(stack.udp, NULL);
    CHECK_EQ(calls, 0);

    /* A reply to an earlier request does not count. */
    begin();
    step();
    CHECK(requested(&q[0]));
    now += 2000;
    step();
    CHECK(requested(&q[1]));
    reply_t r;
    good(&r, &q[0], NTP_NOW, 0, NTP_NOW, 0);
    send_reply(&r, SERVER, 123, q[1].port);
    CHECK_EQ(step(), IP_AGAIN);
    good(&r, &q[1], NTP_NOW, 0, NTP_NOW, 0);
    send_reply(&r, SERVER, 123, q[1].port);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(calls, 1);

    begin();
    sntp_stop(&sntp);
    CHECK_EQ(sntp.result, IP_EABORTED);
    CHECK_EQ(stack.udp, NULL);
}

static void robustness(void)
{
    unsigned taken = 0;
    for (unsigned round = 0; round < 20000; ++round) {
        begin();
        request_t q;
        step();
        CHECK(requested(&q));
        reply_t r;
        good(&r, &q, NTP_NOW + rnd() % 1000, rnd(), NTP_NOW + 1000 + rnd() % 1000, rnd());
        unsigned mode = rnd() % 4;
        if (mode == 0) {
            r.size = rnd() % 49;
        } else if (mode == 1) {
            for (unsigned k = 1 + rnd() % 3; k; --k)
                r.p[rnd() % 48] ^= 1 << (rnd() % 8);
        } else if (mode == 2) {
            r.p[rnd() % 48] = rnd();
        } else {
            for (unsigned k = 0; k < 48; ++k)
                r.p[k] = rnd();
            if (rnd() % 2)
                memcpy(r.p + 24, q.nonce, 8);
        }
        now += rnd() % 500;
        send_reply(&r, SERVER, 123, q.port);
        int result = step();
        if (calls) {
            /* Every check held. */
            ++taken;
            CHECK_EQ(result, IP_OK);
            CHECK(r.size >= 48);
            CHECK_EQ(r.p[0] & 7, 4);
            CHECK((r.p[0] >> 3 & 7) >= 1 && (r.p[0] >> 3 & 7) <= 4);
            CHECK(r.p[0] >> 6 != 3);
            CHECK(r.p[1] >= 1 && r.p[1] <= 15);
            CHECK(!memcmp(r.p + 24, q.nonce, 8));
            CHECK(set_to >= SNTP_FLOOR * 1000000);
        } else {
            CHECK(result == IP_AGAIN || result == SNTP_EKISS);
        }
        sntp_stop(&sntp);
        wire_drop(&wire);
        CHECK_EQ(stack.udp, NULL);
    }
    CHECK(taken > 0);
}

int main(void)
{
    vectors();
    exact();
    rejected();
    retries();
    robustness();
    if (!test_failures)
        puts("SNTP client passes");
    TEST_END();
}
