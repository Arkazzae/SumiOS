/* The DNS resolver against simulated servers on a virtual link. */
#include "ip_wire.h"
#include "../ip/dns.h"
#include "test.h"

static const uint8_t DEVICE[6] = {2, 0, 0, 0, 0, 1}, SERVER_MAC[6] = {2, 0, 0, 0, 0, 2};
#define HOST 0x0a00000fu
#define FIRST 0x0a000035u
#define SECOND 0x0a000036u

static ip_stack_t stack;
static wire_t wire;
static dns_t dns;
static dns_query_t query;
static uint32_t now = 1000;
static uint64_t seed = 0x243f6a8885a308d3u;

static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (uint32_t)seed;
}

static void start(void)
{
    uint8_t key[32] = {7};
    ip_init(&stack, key, now);
    wire_init(&wire, DEVICE);
    ip_attach(&stack, &wire.link);
    ip_configure(&stack, &wire.link, HOST, 0xffffff00u, 0x0a0000feu);
    ip_arp_add(&stack, &wire.link, FIRST, SERVER_MAC);
    ip_arp_add(&stack, &wire.link, SECOND, SERVER_MAC);
    dns_init(&dns, &stack);
    dns_servers(&dns, FIRST, SECOND);
}

static int step(void)
{
    ip_input(&stack, now);
    int r = dns_step(&query, now);
    ip_output(&stack, now);
    return r;
}

typedef struct {
    uint32_t server;
    unsigned port, id, size, type;
    char name[DNS_NAME + 1];
    uint8_t msg[512];
} asked_t;

/* The next query the resolver sent, if any. */
static bool asked(asked_t *a)
{
    uint8_t f[WIRE_SIZE];
    unsigned size;
    while ((size = wire_take(&wire, f))) {
        CHECK(wire_valid(f, size));
        if (wire_be16(f + 12) != 0x800 || f[23] != 17 || wire_be16(f + 36) != 53)
            continue;
        CHECK_EQ(wire_be32(f + 26), HOST);
        a->server = wire_be32(f + 30);
        a->port = wire_be16(f + 34);
        a->size = wire_be16(f + 38) - 8;
        CHECK(a->size <= sizeof a->msg);
        memcpy(a->msg, f + 42, a->size);
        a->id = wire_be16(a->msg);
        CHECK_EQ(a->msg[2], 1); /* A standard query with recursion desired. */
        CHECK_EQ(a->msg[3], 0);
        CHECK_EQ(wire_be16(a->msg + 4), 1);
        size_t end = 0;
        CHECK(dns_name(a->msg, a->size, 12, a->name, &end));
        CHECK_EQ(end + 4, a->size);
        a->type = wire_be16(a->msg + end);
        CHECK(a->type == 1 || a->type == 12); /* A or PTR. */
        CHECK_EQ(wire_be16(a->msg + end + 2), 1);
        CHECK(a->port >= 49152);
        return true;
    }
    return false;
}

static unsigned put_name(uint8_t *p, const char *name)
{
    unsigned at = 0;
    while (*name) {
        unsigned n = 0;
        while (name[n] && name[n] != '.')
            ++n;
        p[at++] = n;
        memcpy(p + at, name, n);
        at += n;
        name += n + (name[n] == '.');
    }
    p[at++] = 0;
    return at;
}

/* A response: header, the question echoed, then records added with rr. */
typedef struct {
    uint8_t m[1400];
    unsigned size, answers;
} response_t;

static void begin(response_t *r, const asked_t *a, unsigned flags)
{
    memcpy(r->m, a->msg, a->size);
    r->size = a->size;
    wire_put16(r->m + 2, 0x8000 | 0x0100 | 0x0080 | flags);
    r->answers = 0;
}

/* name == NULL points at the question. */
static void rr(response_t *r, const char *name, unsigned type, uint32_t ttl, const void *data,
               unsigned length)
{
    uint8_t *p = r->m + r->size;
    unsigned at;
    if (name) {
        at = put_name(p, name);
    } else {
        p[0] = 0xc0, p[1] = 12;
        at = 2;
    }
    wire_put16(p + at, type);
    wire_put16(p + at + 2, 1);
    wire_put32(p + at + 4, ttl);
    wire_put16(p + at + 8, length);
    memcpy(p + at + 10, data, length);
    r->size += at + 10 + length;
    wire_put16(r->m + 6, ++r->answers);
}

static void a_rr(response_t *r, const char *name, uint32_t ttl, uint32_t address)
{
    uint8_t d[4];
    wire_put32(d, address);
    rr(r, name, 1, ttl, d, 4);
}

static void cname_rr(response_t *r, const char *name, uint32_t ttl, const char *alias)
{
    uint8_t d[300];
    rr(r, name, 5, ttl, d, put_name(d, alias));
}

static void ptr_rr(response_t *r, const char *name, uint32_t ttl, const char *target)
{
    uint8_t d[300];
    rr(r, name, 12, ttl, d, put_name(d, target));
}

static void send_from(const response_t *r, uint32_t from, unsigned sport, unsigned dport)
{
    uint8_t f[WIRE_SIZE];
    wire_put(&wire, f, wire_udp(f, DEVICE, SERVER_MAC, from, sport, HOST, dport, r->m, r->size));
}

static void reply(const response_t *r, const asked_t *a)
{
    send_from(r, a->server, 53, a->port);
}

static int wait_result(uint32_t limit)
{
    int result;
    for (uint32_t spent = 0; (result = step()) == IP_AGAIN && spent < limit; spent += 10)
        now += 10;
    return result;
}

static void rfc_vector(void)
{
    /* RFC 1035 4.1.4: F.ISI.ARPA at 20, FOO.F.ISI.ARPA at 40, ARPA at 64
     * and the root at 92. */
    uint8_t m[93] = {0};
    memcpy(m + 20, "\1F\3ISI\4ARPA\0", 12);
    memcpy(m + 40, "\3FOO\xc0\x14", 6);
    memcpy(m + 64, "\xc0\x1a", 2);
    char out[DNS_NAME + 1];
    size_t next = 0;
    CHECK(dns_name(m, sizeof m, 20, out, &next) && !strcmp(out, "f.isi.arpa") && next == 32);
    CHECK(dns_name(m, sizeof m, 40, out, &next) && !strcmp(out, "foo.f.isi.arpa") && next == 46);
    CHECK(dns_name(m, sizeof m, 64, out, &next) && !strcmp(out, "arpa") && next == 66);
    CHECK(dns_name(m, sizeof m, 92, out, &next) && !strcmp(out, "") && next == 93);

    /* Pointers to themselves, forward, past the end; cut names. */
    memcpy(m + 70, "\xc0\x46", 2);
    CHECK(!dns_name(m, sizeof m, 70, out, &next));
    memcpy(m + 70, "\xc0\x50", 2);
    CHECK(!dns_name(m, sizeof m, 70, out, &next));
    CHECK(!dns_name(m, 41, 40, out, &next));
    CHECK(!dns_name(m, 45, 40, out, &next));
    CHECK(!dns_name(m, 30, 20, out, &next));
    CHECK(!dns_name(m, sizeof m, 93, out, &next));
    m[72] = 0x40; /* Reserved label types. */
    CHECK(!dns_name(m, sizeof m, 72, out, &next));
    m[72] = 0x80;
    CHECK(!dns_name(m, sizeof m, 72, out, &next));
    memcpy(m + 72, "\2a.\0", 4); /* A dot inside a label. */
    CHECK(!dns_name(m, sizeof m, 72, out, &next));
    memcpy(m + 72, "\2a\x01\0", 4);
    CHECK(!dns_name(m, sizeof m, 72, out, &next));

    /* 254 characters is one too many; 253 fits. */
    uint8_t big[300] = {0};
    unsigned at = 0;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned n = i < 3 ? 63 : 61;
        big[at++] = n;
        memset(big + at, 'a', n);
        at += n;
    }
    big[at++] = 0;
    CHECK(dns_name(big, at, 0, out, &next) && strlen(out) == 253);
    big[192]++; /* The last label grows by one. */
    memmove(big + 255, big + 254, 1);
    big[254] = 'a';
    big[256] = 0;
    CHECK(!dns_name(big, 257, 0, out, &next));

    /* A chain of backward pointers longer than the jump limit. */
    uint8_t chain[200] = {0};
    for (unsigned i = 1; i < 100; ++i)
        chain[2 * i] = 0xc0, chain[2 * i + 1] = 2 * (i - 1);
    CHECK(dns_name(chain, sizeof chain, 2 * 30, out, &next));
    CHECK(!dns_name(chain, sizeof chain, 2 * 99, out, &next));
}

static void reverse(void)
{
    start();
    asked_t a;
    response_t r;

    /* 1.2.3.4 asks for 4.3.2.1.in-addr.arpa, a PTR query. */
    CHECK_EQ(dns_reverse(&dns, &query, 0x01020304u, now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    CHECK_EQ(a.type, 12);
    CHECK(!strcmp(a.name, "4.3.2.1.in-addr.arpa"));

    /* An A record and a PTR owned by something else are ignored; the PTR
     * of the question is the answer. */
    begin(&r, &a, 0);
    a_rr(&r, NULL, 300, 0x05060708u);
    ptr_rr(&r, "other.example", 300, "wrong.example");
    ptr_rr(&r, NULL, 300, "host.example.com");
    reply(&r, &a);
    CHECK_EQ(step(), IP_OK);
    CHECK(!strcmp(query.name, "host.example.com"));
    CHECK_EQ(stack.udp, NULL);

    /* A PTR whose name is a pointer back to the question. */
    CHECK_EQ(dns_reverse(&dns, &query, 0x01020304u, now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0);
    uint8_t ptr[2] = {0xc0, 12};
    rr(&r, NULL, 12, 300, ptr, sizeof ptr);
    reply(&r, &a);
    CHECK_EQ(step(), IP_OK);
    CHECK(!strcmp(query.name, "4.3.2.1.in-addr.arpa"));

    /* No name exists. */
    CHECK_EQ(dns_reverse(&dns, &query, 0x0a000001u, now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 3);
    reply(&r, &a);
    CHECK_EQ(step(), DNS_ENXDOMAIN);

    /* The name exists without a PTR. */
    CHECK_EQ(dns_reverse(&dns, &query, 0x0a000002u, now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0);
    a_rr(&r, NULL, 300, 0x05060708u);
    reply(&r, &a);
    CHECK_EQ(step(), DNS_ENODATA);

    /* A truncated answer fails outright. */
    CHECK_EQ(dns_reverse(&dns, &query, 0x0a000003u, now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0x0200);
    ptr_rr(&r, NULL, 300, "host.example.com");
    reply(&r, &a);
    CHECK_EQ(step(), DNS_ETRUNCATED);

    /* Every server answers SERVFAIL. */
    CHECK_EQ(dns_reverse(&dns, &query, 0x0a000004u, now), IP_AGAIN);
    for (unsigned i = 0; i < DNS_ROUNDS * 2; ++i) {
        step();
        CHECK(asked(&a));
        begin(&r, &a, 2);
        reply(&r, &a);
    }
    CHECK_EQ(wait_result(0), DNS_EFAILED);

    /* With no servers the query is unreachable at once. */
    dns_servers(&dns, 0, 0);
    CHECK_EQ(dns_reverse(&dns, &query, 0x0a000005u, now), IP_EUNREACH);
    CHECK_EQ(stack.udp, NULL);

    /* A cancelled reverse query leaves no socket. */
    dns_servers(&dns, FIRST, SECOND);
    CHECK_EQ(dns_reverse(&dns, &query, 0x0a000006u, now), IP_AGAIN);
    step();
    dns_cancel(&query);
    CHECK_EQ(query.result, IP_EABORTED);
    CHECK_EQ(stack.udp, NULL);
}

static void names(void)
{
    static const char *good[] = {"a", "example.com", "Example.COM.", "a-b.c_d.e1", "1.2.3",
                                 "x.y.z.w.v"};
    static const char *bad[] = {"", ".", "a..b", ".a", "-a.b", "a-.b", "a b", "a/b", "ä.com",
                                "a.b..", "a\x01"};
    for (unsigned i = 0; i < sizeof good / sizeof *good; ++i)
        CHECK(dns_valid(good[i]));
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i)
        CHECK(!dns_valid(bad[i]));
    char label[70], name[300];
    memset(label, 'a', 63);
    label[63] = 0;
    CHECK(dns_valid(label));
    memset(label, 'a', 64);
    label[64] = 0;
    CHECK(!dns_valid(label));
    memset(name, 'a', 253);
    for (unsigned i = 63; i < 253; i += 64)
        name[i] = '.';
    name[253] = 0;
    CHECK(dns_valid(name));
    name[253] = 'a';
    name[254] = 0;
    CHECK(!dns_valid(name));

    start();
    asked_t a;
    CHECK_EQ(dns_resolve(&dns, &query, "192.168.1.20", now), IP_OK);
    CHECK_EQ(query.address, 0xc0a80114u);
    CHECK_EQ(dns_resolve(&dns, &query, "a..b", now), IP_EINVAL);
    CHECK_EQ(dns_resolve(&dns, &query, "", now), IP_EINVAL);
    CHECK_EQ(dns_resolve(&dns, &query, name, now), IP_EINVAL);
    ip_output(&stack, now);
    CHECK(!asked(&a));
    dns_servers(&dns, 0, 0);
    CHECK_EQ(dns_resolve(&dns, &query, "example.com", now), IP_EUNREACH);
    CHECK_EQ(stack.udp, NULL);
}

static void plain(void)
{
    start();
    asked_t a;
    response_t r;
    CHECK_EQ(dns_resolve(&dns, &query, "WWW.Example.com.", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    CHECK_EQ(a.server, FIRST);
    CHECK(!strcmp(a.name, "www.example.com"));
    CHECK(!strcmp(query.name, "www.example.com"));

    /* Each of these is ignored. */
    begin(&r, &a, 0);
    a_rr(&r, NULL, 300, 0x5db8d822u);
    send_from(&r, SECOND, 53, a.port); /* Another server. */
    send_from(&r, FIRST, 5353, a.port);
    send_from(&r, FIRST, 53, a.port ^ 1); /* Another port: no socket. */
    wire_put16(r.m, a.id ^ 0x100);
    reply(&r, &a);
    wire_put16(r.m, a.id);
    wire_put16(r.m + 2, 0x0180); /* A query, not a response. */
    reply(&r, &a);
    wire_put16(r.m + 2, 0x8980); /* Opcode 1. */
    reply(&r, &a);
    wire_put16(r.m + 2, 0x8180);
    wire_put16(r.m + 4, 2);
    reply(&r, &a);
    wire_put16(r.m + 4, 1);
    r.m[13] ^= 1; /* Another question. */
    reply(&r, &a);
    r.m[13] ^= 1;
    wire_put16(r.m + a.size - 4, 28); /* The question for AAAA. */
    reply(&r, &a);
    wire_put16(r.m + a.size - 4, 1);
    r.size -= 3; /* A record cut short. */
    reply(&r, &a);
    r.size += 3;
    CHECK_EQ(step(), IP_AGAIN);

    /* Upper case in the echoed question is fine (RFC 4343). */
    r.m[13] = 'W';
    reply(&r, &a);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(query.address, 0x5db8d822u);
    CHECK_EQ(stack.udp, NULL);

    /* From the cache until the TTL runs out. */
    now += 299000;
    CHECK_EQ(dns_resolve(&dns, &query, "www.example.COM", now), IP_OK);
    CHECK_EQ(query.address, 0x5db8d822u);
    now += 1000;
    CHECK_EQ(dns_resolve(&dns, &query, "www.example.com", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0);
    a_rr(&r, NULL, 0, 0x01020304u); /* TTL 0: used once, never kept. */
    reply(&r, &a);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(query.address, 0x01020304u);
    CHECK_EQ(dns_resolve(&dns, &query, "www.example.com", now), IP_AGAIN);
    dns_cancel(&query);
    wire_drop(&wire);
    CHECK_EQ(query.result, IP_EABORTED);
    CHECK_EQ(stack.udp, NULL);

    /* A TTL with the top bit set counts as 0. Huge TTLs are capped at a day. */
    CHECK_EQ(dns_resolve(&dns, &query, "big.example", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0);
    a_rr(&r, NULL, 0x80000000u, 0x01010101u);
    reply(&r, &a);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(dns_resolve(&dns, &query, "big.example", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0);
    a_rr(&r, NULL, 0x7fffffffu, 0x01010102u);
    reply(&r, &a);
    CHECK_EQ(step(), IP_OK);
    now += 86399000;
    CHECK_EQ(dns_resolve(&dns, &query, "big.example", now), IP_OK);
    now += 1000;
    CHECK_EQ(dns_resolve(&dns, &query, "big.example", now), IP_AGAIN);
    dns_cancel(&query);
    wire_drop(&wire);
}

static void cache(void)
{
    start();
    static const char *hosts[] = {"a.test", "b.test", "c.test", "d.test", "e.test"};
    for (unsigned i = 0; i < 5; ++i) {
        asked_t a;
        response_t r;
        CHECK_EQ(dns_resolve(&dns, &query, hosts[i], now), IP_AGAIN);
        step();
        CHECK(asked(&a));
        begin(&r, &a, 0);
        a_rr(&r, NULL, 100 + 10 * i, 0x0a000100u + i);
        reply(&r, &a);
        CHECK_EQ(step(), IP_OK);
    }
    /* The entry closest to expiry made room for the fifth. */
    CHECK_EQ(dns_resolve(&dns, &query, "a.test", now), IP_AGAIN);
    dns_cancel(&query);
    wire_drop(&wire);
    for (unsigned i = 1; i < 5; ++i) {
        CHECK_EQ(dns_resolve(&dns, &query, hosts[i], now), IP_OK);
        CHECK_EQ(query.address, 0x0a000100u + i);
    }
    dns_flush(&dns);
    CHECK_EQ(dns_resolve(&dns, &query, "b.test", now), IP_AGAIN);
    dns_cancel(&query);
    wire_drop(&wire);
}

static void cnames(void)
{
    start();
    asked_t a;
    response_t r;
    /* www -> web -> edge -> A, the smallest TTL wins. */
    CHECK_EQ(dns_resolve(&dns, &query, "www.site.test", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0);
    a_rr(&r, "other.test", 999, 0x09090909u); /* Unrelated records are skipped. */
    cname_rr(&r, NULL, 600, "web.site.test");
    a_rr(&r, "edge.cdn.test", 60, 0x0b0b0b0bu);
    cname_rr(&r, "web.site.test", 120, "edge.cdn.test");
    reply(&r, &a);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(query.address, 0x0b0b0b0bu);
    CHECK_EQ(query.ttl, 60);

    /* The answer ends at an alias: the alias is asked for. */
    CHECK_EQ(dns_resolve(&dns, &query, "mail.site.test", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0);
    cname_rr(&r, NULL, 600, "mx.far.test");
    reply(&r, &a);
    CHECK_EQ(step(), IP_AGAIN);
    asked_t b;
    CHECK(asked(&b));
    CHECK(!strcmp(b.name, "mx.far.test"));
    CHECK(b.id != a.id || b.port != a.port);
    CHECK_EQ(b.server, FIRST);
    begin(&r, &b, 0);
    a_rr(&r, NULL, 30, 0x0c0c0c0cu);
    reply(&r, &b);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(query.address, 0x0c0c0c0cu);
    CHECK_EQ(query.ttl, 30);
    CHECK_EQ(dns_resolve(&dns, &query, "mail.site.test", now), IP_OK); /* Cached by its name. */

    /* Eight CNAMEs are followed, nine are not, and a loop ends. */
    for (unsigned links = 8; links <= 10; ++links) {
        dns_flush(&dns);
        CHECK_EQ(dns_resolve(&dns, &query, "n0.test", now), IP_AGAIN);
        step();
        CHECK(asked(&a));
        begin(&r, &a, 0);
        for (unsigned i = 0; i < links; ++i) {
            char from[8] = "n0.test", to[8] = "n0.test";
            from[1] = '0' + (links == 10 ? i % 2 : i);
            to[1] = '0' + (links == 10 ? (i + 1) % 2 : i + 1);
            cname_rr(&r, from, 60, to);
        }
        if (links < 10)
            a_rr(&r, links == 8 ? "n8.test" : "n9.test", 60, 0x0d0d0d0du);
        reply(&r, &a);
        CHECK_EQ(step(), links == 8 ? IP_OK : DNS_ELOOP);
    }

    /* Depth counts across re-queries too. */
    CHECK_EQ(dns_resolve(&dns, &query, "hop0.test", now), IP_AGAIN);
    step();
    int result = IP_AGAIN;
    for (unsigned i = 0; i < 12 && result == IP_AGAIN; ++i) {
        CHECK(asked(&a));
        char to[12] = "hop0.test";
        to[3] = 'a' + i + 1;
        begin(&r, &a, 0);
        cname_rr(&r, NULL, 60, to);
        reply(&r, &a);
        result = step();
    }
    CHECK_EQ(result, DNS_ELOOP);
    CHECK_EQ(stack.udp, NULL);
}

static void failures(void)
{
    start();
    asked_t a;
    response_t r;
    /* NXDOMAIN ends at once. */
    CHECK_EQ(dns_resolve(&dns, &query, "none.test", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 3);
    reply(&r, &a);
    CHECK_EQ(step(), DNS_ENXDOMAIN);
    CHECK(!asked(&a));
    CHECK_EQ(dns_resolve(&dns, &query, "none.test", now), IP_AGAIN); /* Not cached. */
    dns_cancel(&query);
    wire_drop(&wire);

    /* No A record. */
    CHECK_EQ(dns_resolve(&dns, &query, "empty.test", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0);
    rr(&r, NULL, 16, 60, "\4text", 5);
    reply(&r, &a);
    CHECK_EQ(step(), DNS_ENODATA);

    /* SERVFAIL moves to the other server at once. */
    CHECK_EQ(dns_resolve(&dns, &query, "flaky.test", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    CHECK_EQ(a.server, FIRST);
    begin(&r, &a, 2);
    reply(&r, &a);
    CHECK_EQ(step(), IP_AGAIN);
    asked_t b;
    CHECK(asked(&b));
    CHECK_EQ(b.server, SECOND);
    begin(&r, &b, 0);
    a_rr(&r, NULL, 60, 0x0e0e0e0eu);
    reply(&r, &a); /* To the old port: closed. */
    CHECK_EQ(step(), IP_AGAIN);
    reply(&r, &b);
    CHECK_EQ(step(), IP_OK);
    CHECK_EQ(query.address, 0x0e0e0e0eu);

    /* REFUSED everywhere. */
    CHECK_EQ(dns_resolve(&dns, &query, "closed.test", now), IP_AGAIN);
    unsigned asks = 0;
    int result;
    while ((result = step()) == IP_AGAIN) {
        while (asked(&a)) {
            ++asks;
            begin(&r, &a, 5);
            reply(&r, &a);
        }
    }
    CHECK_EQ(result, DNS_EFAILED);
    CHECK_EQ(asks, 6);

    /* Truncated answers fail: there is no TCP. */
    CHECK_EQ(dns_resolve(&dns, &query, "large.test", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    begin(&r, &a, 0x0200);
    reply(&r, &a);
    CHECK_EQ(step(), DNS_ETRUNCATED);

    /* Silence: 1 s per server, then 2 s, then 4 s, each with a new ID and port. */
    uint32_t begun = now;
    CHECK_EQ(dns_resolve(&dns, &query, "quiet.test", now), IP_AGAIN);
    static const uint32_t at[] = {0, 1000, 2000, 4000, 6000, 10000};
    asked_t seen[6];
    unsigned n = 0;
    while ((result = step()) == IP_AGAIN) {
        while (n < 6 && asked(&seen[n])) {
            CHECK_EQ(now - begun, at[n]);
            CHECK_EQ(seen[n].server, n % 2 ? SECOND : FIRST);
            if (n)
                CHECK(seen[n].id != seen[n - 1].id || seen[n].port != seen[n - 1].port);
            ++n;
        }
        now += 10;
    }
    CHECK_EQ(n, 6);
    CHECK_EQ(result, IP_ETIMEDOUT);
    CHECK_EQ(now - begun, 14000);
    CHECK_EQ(stack.udp, NULL);

    /* One server: three tries, 7 s in all. */
    dns_servers(&dns, 0, SECOND);
    begun = now;
    CHECK_EQ(dns_resolve(&dns, &query, "quiet.test", now), IP_AGAIN);
    n = 0;
    while ((result = step()) == IP_AGAIN) {
        while (asked(&a)) {
            CHECK_EQ(a.server, SECOND);
            ++n;
        }
        now += 10;
    }
    CHECK_EQ(n, 3);
    CHECK_EQ(now - begun, 7000);
    CHECK_EQ(result, IP_ETIMEDOUT);

    /* The servers go away with the lease, while the query waits for its
     * answer and while it waits for the link. Neither asks address 0 nor
     * takes an answer from it. */
    for (int busy = 0; busy < 2; ++busy) {
        dns_servers(&dns, FIRST, SECOND);
        wire.busy = busy;
        CHECK_EQ(dns_resolve(&dns, &query, "gone.test", now), IP_AGAIN);
        CHECK_EQ(asked(&a), !busy);
        dns_servers(&dns, 0, 0);
        if (!busy) {
            begin(&r, &a, 0);
            a_rr(&r, NULL, 60, 0x0e0e0e0eu);
            reply(&r, &a);
            send_from(&r, 0, 53, a.port);
        }
        CHECK_EQ(step(), IP_AGAIN);
        wire.busy = false;
        CHECK_EQ(wait_result(1000), IP_ETIMEDOUT);
        CHECK(!asked(&a) && !stack.udp);
    }

    /* A late answer still counts while the query runs. */
    dns_servers(&dns, FIRST, SECOND);
    CHECK_EQ(dns_resolve(&dns, &query, "slow.test", now), IP_AGAIN);
    step();
    CHECK(asked(&a));
    now += 900;
    begin(&r, &a, 0);
    a_rr(&r, NULL, 60, 0x0f0f0f0fu);
    reply(&r, &a);
    CHECK_EQ(wait_result(100), IP_OK);
}

static void robustness(void)
{
    start();
    unsigned done = 0;
    for (unsigned round = 0; round < 5000; ++round) {
        asked_t a;
        response_t r;
        dns_flush(&dns);
        CHECK_EQ(dns_resolve(&dns, &query, "fuzz.test", now), IP_AGAIN);
        step();
        CHECK(asked(&a));
        begin(&r, &a, rnd() % 4 ? 0 : rnd() & 0x7ff);
        unsigned records = rnd() % 5;
        for (unsigned i = 0; i < records; ++i) {
            if (rnd() % 2)
                a_rr(&r, rnd() % 2 ? NULL : "x.test", rnd(), rnd());
            else
                cname_rr(&r, rnd() % 2 ? NULL : "x.test", rnd(), rnd() % 2 ? "x.test" : "y.test");
        }
        unsigned mode = rnd() % 5;
        if (mode == 0) {
            r.size = rnd() % (r.size + 1);
        } else if (mode == 1) {
            for (unsigned k = 1 + rnd() % 6; k; --k)
                r.m[rnd() % r.size] = rnd();
        } else if (mode == 2) {
            for (unsigned k = a.size; k < r.size; ++k)
                r.m[k] = rnd();
        } else if (mode == 3) {
            r.size = a.size + rnd() % 300;
            for (unsigned k = a.size; k < r.size; ++k)
                r.m[k] = rnd() % 3 ? rnd() : 0xc0;
        }
        reply(&r, &a);
        int result = step();
        CHECK(result == IP_AGAIN || result == IP_OK || (result <= -20 && result >= -24));
        if (result == IP_OK)
            ++done;
        /* Whatever happened, the query ends within its time limit. */
        result = wait_result(30000);
        while (asked(&a))
            ;
        CHECK(result != IP_AGAIN);
        dns_cancel(&query);
        wire_drop(&wire);
        CHECK_EQ(stack.udp, NULL);
    }
    CHECK(done > 0);

    /* dns_name on random bytes never reads outside or writes a bad name. */
    for (unsigned round = 0; round < 100000; ++round) {
        uint8_t m[64];
        size_t size = 1 + rnd() % sizeof m, next = 0;
        for (size_t i = 0; i < size; ++i)
            m[i] = rnd() % 4 ? rnd() % 8 : rnd();
        char out[DNS_NAME + 1];
        size_t at = rnd() % size;
        if (dns_name(m, size, at, out, &next)) {
            CHECK(strlen(out) <= DNS_NAME);
            CHECK(next > at && next <= size);
        }
    }
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    rfc_vector();
    names();
    plain();
    cache();
    cnames();
    reverse();
    failures();
    robustness();
    if (!test_failures)
        puts("DNS resolver passes");
    TEST_END();
}
