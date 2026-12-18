/* The device's name on the local network: probing, announcing, answering and giving up the name,
 * and packets built to break the reader. */
#include <string.h>

#include "portal/mdns.h"
#include "test.h"

static const uint32_t ip = 192u << 24 | 168u << 16 | 1u << 8 | 23u;
static const uint32_t mac = 192u << 24 | 168u << 16 | 1u << 8 | 10u; /* Another host. */

/* --- Packets by hand --- */

typedef struct {
    uint8_t d[1024];
    size_t n;
} buf_t;

static void b8(buf_t *b, uint8_t v)
{
    b->d[b->n++] = v;
}

static void b16(buf_t *b, uint16_t v)
{
    b8(b, (uint8_t)(v >> 8));
    b8(b, (uint8_t)v);
}

static void b32(buf_t *b, uint32_t v)
{
    b16(b, (uint16_t)(v >> 16));
    b16(b, (uint16_t)v);
}

static void bname(buf_t *b, const char *dotted)
{
    while (*dotted) {
        const char *dot = strchr(dotted, '.');
        size_t len = dot ? (size_t)(dot - dotted) : strlen(dotted);
        b8(b, (uint8_t)len);
        memcpy(b->d + b->n, dotted, len);
        b->n += len;
        dotted += len + (dot ? 1 : 0);
    }
    b8(b, 0);
}

static void header(buf_t *b, uint16_t id, uint16_t flags, uint16_t qd, uint16_t an, uint16_t ns,
                   uint16_t ar)
{
    b->n = 0;
    b16(b, id);
    b16(b, flags);
    b16(b, qd);
    b16(b, an);
    b16(b, ns);
    b16(b, ar);
}

static void a_record(buf_t *b, uint16_t klass, uint32_t ttl, uint32_t address)
{
    b16(b, 1);
    b16(b, klass);
    b32(b, ttl);
    b16(b, 4);
    b32(b, address);
}

/* One question for `name` of `type`, as a QM or QU query from `from`:5353. */
static bool ask(portal_mdns_t *m, const char *name, uint16_t type, bool qu, uint16_t port,
                portal_mdns_packet_t *out)
{
    buf_t b;
    header(&b, 0x1234, 0, 1, 0, 0, 0);
    bname(&b, name);
    b16(&b, type);
    b16(&b, qu ? 0x8001 : 1);
    return portal_mdns_receive(m, b.d, b.n, mac, port, out);
}

/* --- Reading what was sent --- */

static uint16_t g16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

static uint32_t g32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static const uint8_t sumi_wire[] = "\4sumi\5local";

/* Skips a name in a packet built by the responder: a full name or a pointer. */
static size_t skip_name(const uint8_t *d, size_t at)
{
    while (d[at]) {
        if ((d[at] & 0xc0) == 0xc0)
            return at + 2;
        at += 1 + d[at];
    }
    return at + 1;
}

typedef struct {
    uint16_t type, klass;
    uint32_t ttl;
    uint16_t size;
    const uint8_t *data;
} rr_t;

/* The records of a packet built here, after its questions. */
static int records(const portal_mdns_packet_t *p, rr_t *rr, int max)
{
    const uint8_t *d = p->data;
    int qd = g16(d + 4), n = g16(d + 6) + g16(d + 8) + g16(d + 10);
    size_t at = 12;
    for (int i = 0; i < qd; i++)
        at = skip_name(d, at) + 4;
    for (int i = 0; i < n && i < max; i++) {
        at = skip_name(d, at);
        rr[i].type = g16(d + at);
        rr[i].klass = g16(d + at + 2);
        rr[i].ttl = g32(d + at + 4);
        rr[i].size = g16(d + at + 8);
        rr[i].data = d + at + 10;
        at += 10 + rr[i].size;
    }
    CHECK_EQ(at, p->size);
    return n;
}

static void check_nsec(const rr_t *r, uint16_t klass, uint32_t ttl)
{
    CHECK_EQ(r->type, 47);
    CHECK_EQ(r->klass, klass);
    CHECK_EQ(r->ttl, ttl);
    CHECK_EQ(r->size, sizeof sumi_wire + 3);
    CHECK(!memcmp(r->data, sumi_wire, sizeof sumi_wire));
    CHECK(!memcmp(r->data + sizeof sumi_wire, "\0\1\x40", 3));
}

static void check_a(const rr_t *r, uint16_t klass, uint32_t ttl, uint32_t address)
{
    CHECK_EQ(r->type, 1);
    CHECK_EQ(r->klass, klass);
    CHECK_EQ(r->ttl, ttl);
    CHECK_EQ(r->size, 4);
    CHECK_EQ(g32(r->data), address);
}

/* Runs the first probes and announcements, until the name is held and quiet. */
static void ready(portal_mdns_t *m, const char *base)
{
    portal_mdns_packet_t out;
    CHECK(portal_mdns_begin(m, base, ip));
    for (int i = 0; i < 5; i++)
        CHECK(portal_mdns_time(m, portal_mdns_wait(m), &out));
    CHECK_EQ(m->state, PORTAL_MDNS_READY);
}

/* --- Starting --- */

static void bases(void)
{
    portal_mdns_t m;
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK(!strcmp(m.name, "sumi.local"));
    CHECK(portal_mdns_begin(&m, "Sumi-Test9", ip));
    CHECK(!strcmp(m.name, "sumi-test9.local"));
    CHECK(portal_mdns_begin(&m, "abcdefghijklmno", ip));
    CHECK(!portal_mdns_begin(&m, "abcdefghijklmnop", ip));
    CHECK_EQ(m.state, PORTAL_MDNS_OFF);
    CHECK(!portal_mdns_begin(&m, "", ip));
    CHECK(!portal_mdns_begin(&m, NULL, ip));
    CHECK(!portal_mdns_begin(&m, "-sumi", ip));
    CHECK(!portal_mdns_begin(&m, "sumi-", ip));
    CHECK(!portal_mdns_begin(&m, "su.mi", ip));
    CHECK(!portal_mdns_begin(&m, "su mi", ip));
    portal_mdns_packet_t out;
    CHECK(!portal_mdns_time(&m, 1000, &out));
    CHECK_EQ(portal_mdns_wait(&m), PORTAL_MDNS_NEVER);
}

/* Probes at 0, 250 and 500 ms, announcements at 750 and 1750 ms. */
static void timing(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK_EQ(portal_mdns_wait(&m), 0);
    CHECK(portal_mdns_held(&m) == NULL);
    for (int i = 0; i < 3; i++) {
        if (i) {
            CHECK(!portal_mdns_time(&m, 249, &out));
            CHECK_EQ(portal_mdns_wait(&m), 1);
        }
        CHECK(portal_mdns_time(&m, i ? 1 : 0, &out));
        CHECK_EQ(m.state, PORTAL_MDNS_PROBING);
        CHECK_EQ(portal_mdns_wait(&m), 250);
        CHECK(!out.unicast);
        CHECK_EQ(out.address, PORTAL_MDNS_GROUP);
        CHECK_EQ(out.port, 5353);
        /* A query with the name as a question of any type and our record as the authority. */
        const uint8_t *d = out.data;
        CHECK_EQ(g16(d), 0);
        CHECK_EQ(g16(d + 2), 0);
        CHECK_EQ(g16(d + 4), 1);
        CHECK_EQ(g16(d + 6), 0);
        CHECK_EQ(g16(d + 8), 1);
        CHECK_EQ(g16(d + 10), 0);
        CHECK(!memcmp(d + 12, sumi_wire, sizeof sumi_wire));
        size_t at = 12 + sizeof sumi_wire;
        CHECK_EQ(g16(d + at), 255);
        CHECK_EQ(g16(d + at + 2), i == 0 ? 0x8001 : 1); /* Only the first asks for unicast. */
        rr_t rr[1];
        CHECK_EQ(records(&out, rr, 1), 1);
        check_a(&rr[0], 1, 120, ip);
        CHECK(portal_mdns_held(&m) == NULL);
        /* Nobody is answered while probing. */
        CHECK(!ask(&m, "sumi.local", 1, false, 5353, &out));
    }
    for (int i = 0; i < 2; i++) {
        uint32_t gap = i ? 1000 : 250;
        CHECK(!portal_mdns_time(&m, gap - 1, &out));
        CHECK(portal_mdns_time(&m, 1, &out));
        CHECK(!strcmp(portal_mdns_held(&m), "sumi.local"));
        CHECK(!out.unicast);
        CHECK_EQ(g16(out.data), 0);
        CHECK_EQ(g16(out.data + 2), 0x8400);
        CHECK_EQ(g16(out.data + 4), 0);
        CHECK_EQ(g16(out.data + 6), 1);
        CHECK_EQ(g16(out.data + 10), 1);
        rr_t rr[2];
        CHECK_EQ(records(&out, rr, 2), 2);
        check_a(&rr[0], 0x8001, 120, ip);
        check_nsec(&rr[1], 0x8001, 120);
    }
    CHECK_EQ(m.state, PORTAL_MDNS_READY);
    CHECK_EQ(portal_mdns_wait(&m), PORTAL_MDNS_NEVER);
    CHECK(!portal_mdns_time(&m, 3600000, &out));
    CHECK(!strcmp(portal_mdns_held(&m), "sumi.local"));

    /* A late call sends one packet, and the next keeps its full gap. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK(portal_mdns_time(&m, 5000, &out));
    CHECK_EQ(portal_mdns_wait(&m), 250);
}

/* --- Answers --- */

/* A query as macOS builds them when it asks for both addresses, from the RFC's format: one A
 * question asking for unicast, a second AAAA one whose name points at the first, and an EDNS0
 * record with the owner option in the additionals. */
static void mac_query(void)
{
    static const uint8_t query[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
        4,    's',  'u',  'm',  'i',  5,    'l',  'o',  'c',  'a',  'l',  0,
        0x00, 0x01, 0x80, 0x01,                         /* A, IN, unicast please */
        0xc0, 0x0c, 0x00, 0x1c, 0x80, 0x01,             /* AAAA, IN, unicast please */
        0x00, 0x00, 0x29, 0x05, 0xa0, 0x00, 0x00, 0x11, /* OPT, 1440 bytes */
        0x94, 0x00, 0x0c, 0x00, 0x04, 0x00, 0x08, 0x00, /* owner option */
        0x4f, 0x3c, 0x22, 0xa8, 0x11, 0x5e, 0x07,
    };
    portal_mdns_t m;
    portal_mdns_packet_t out;
    ready(&m, "sumi");
    CHECK(portal_mdns_receive(&m, query, sizeof query, mac, 5353, &out));
    CHECK(out.unicast);
    CHECK_EQ(out.address, mac);
    CHECK_EQ(out.port, 5353);
    CHECK_EQ(g16(out.data), 0);
    CHECK_EQ(g16(out.data + 2), 0x8400);
    CHECK_EQ(g16(out.data + 4), 0);
    CHECK_EQ(g16(out.data + 6), 2);
    CHECK_EQ(g16(out.data + 10), 0);
    rr_t rr[2];
    CHECK_EQ(records(&out, rr, 2), 2);
    check_a(&rr[0], 0x8001, 120, ip);
    check_nsec(&rr[1], 0x8001, 120); /* There is no AAAA. */
    CHECK(!memcmp(out.data + 12, sumi_wire, sizeof sumi_wire));

    /* What macOS really sent first for `dns-sd -G v4` on a name it had not cached: one A
     * question asking for unicast, and nothing else. Only the name is changed. */
    static const uint8_t seen[] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 4, 's', 'u', 'm',
        'i',  5,    'l',  'o',  'c',  'a',  'l',  0,    0x00, 0x01, 0x80, 0x01,
    };
    CHECK(portal_mdns_receive(&m, seen, sizeof seen, mac, 5353, &out));
    CHECK(out.unicast);
    CHECK_EQ(records(&out, rr, 2), 2);
    check_a(&rr[0], 0x8001, 120, ip);
    check_nsec(&rr[1], 0x8001, 120);
}

static void questions(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    ready(&m, "sumi");
    rr_t rr[2];

    /* QM: to the group, the NSEC as an additional. */
    CHECK(ask(&m, "sumi.local", 1, false, 5353, &out));
    CHECK(!out.unicast);
    CHECK_EQ(out.address, PORTAL_MDNS_GROUP);
    CHECK_EQ(g16(out.data + 6), 1);
    CHECK_EQ(g16(out.data + 10), 1);
    CHECK_EQ(records(&out, rr, 2), 2);
    check_a(&rr[0], 0x8001, 120, ip);
    check_nsec(&rr[1], 0x8001, 120);

    /* QU: to whoever asked. */
    CHECK(ask(&m, "sumi.local", 1, true, 5353, &out));
    CHECK(out.unicast);
    CHECK_EQ(out.address, mac);
    CHECK_EQ(out.port, 5353);

    /* Any type is answered as A. */
    CHECK(ask(&m, "sumi.local", 255, false, 5353, &out));
    CHECK_EQ(records(&out, rr, 2), 2);
    check_a(&rr[0], 0x8001, 120, ip);

    /* AAAA alone: only the NSEC, as an answer. */
    CHECK(ask(&m, "sumi.local", 28, false, 5353, &out));
    CHECK_EQ(g16(out.data + 6), 1);
    CHECK_EQ(g16(out.data + 10), 0);
    CHECK_EQ(records(&out, rr, 1), 1);
    check_nsec(&rr[0], 0x8001, 120);

    /* One QU and one QM question: to the group. */
    buf_t b;
    header(&b, 0, 0, 2, 0, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 0x8001);
    b16(&b, 0xc00c);
    b16(&b, 28);
    b16(&b, 1);
    CHECK(portal_mdns_receive(&m, b.d, b.n, mac, 5353, &out));
    CHECK(!out.unicast);

    /* Letter case does not count. */
    CHECK(ask(&m, "SuMi.LOCAL", 1, false, 5353, &out));
    CHECK(ask(&m, "SUMI.local", 1, true, 5353, &out));

    /* Other names, other classes, and answers that come as queries, are not ours. */
    CHECK(!ask(&m, "sumi-2.local", 1, false, 5353, &out));
    CHECK(!ask(&m, "sumi.local.evil", 1, false, 5353, &out));
    CHECK(!ask(&m, "xsumi.local", 1, false, 5353, &out));
    CHECK(!ask(&m, "sumi", 1, false, 5353, &out));
    CHECK(!ask(&m, "local", 1, false, 5353, &out));
    header(&b, 0, 0, 1, 0, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 3); /* Chaos */
    CHECK(!portal_mdns_receive(&m, b.d, b.n, mac, 5353, &out));
    /* A label with a dot inside it is a different name. */
    header(&b, 0, 0, 1, 0, 0, 0);
    b8(&b, 10);
    memcpy(b.d + b.n, "sumi.local", 10);
    b.n += 10;
    b8(&b, 0);
    b16(&b, 1);
    b16(&b, 1);
    CHECK(!portal_mdns_receive(&m, b.d, b.n, mac, 5353, &out));
    /* Another opcode, or an error code, is not read. */
    header(&b, 0, 0x2000, 1, 0, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 1);
    CHECK(!portal_mdns_receive(&m, b.d, b.n, mac, 5353, &out));
    b.d[3] = 3;
    b.d[2] = 0;
    CHECK(!portal_mdns_receive(&m, b.d, b.n, mac, 5353, &out));
    b.d[3] = 0;
    CHECK(portal_mdns_receive(&m, b.d, b.n, mac, 5353, &out));
    /* Our own query, handed back by the network. */
    CHECK(!portal_mdns_receive(&m, b.d, b.n, ip, 5353, &out));
}

/* Resolvers that are not multicast DNS ask from another port and get a plain DNS answer. */
static void legacy(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    ready(&m, "sumi");
    buf_t b;
    header(&b, 0xbeef, 0x0100, 1, 0, 0, 0);
    bname(&b, "Sumi.Local");
    b16(&b, 1);
    b16(&b, 1);
    CHECK(portal_mdns_receive(&m, b.d, b.n, mac, 53211, &out));
    CHECK(out.unicast);
    CHECK_EQ(out.address, mac);
    CHECK_EQ(out.port, 53211);
    CHECK_EQ(g16(out.data), 0xbeef);
    CHECK_EQ(g16(out.data + 2), 0x8400);
    CHECK_EQ(g16(out.data + 4), 1);
    CHECK_EQ(g16(out.data + 6), 1);
    CHECK_EQ(g16(out.data + 10), 1);
    CHECK(!memcmp(out.data + 12, sumi_wire, sizeof sumi_wire));
    CHECK_EQ(g16(out.data + 12 + sizeof sumi_wire), 1);
    CHECK_EQ(g16(out.data + 14 + sizeof sumi_wire), 1);
    rr_t rr[2];
    CHECK_EQ(records(&out, rr, 2), 2);
    /* A short TTL and no cache-flush bit. */
    check_a(&rr[0], 1, 10, ip);
    check_nsec(&rr[1], 1, 10);

    /* Even with the unicast bit set and for AAAA. */
    header(&b, 7, 0, 1, 0, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 28);
    b16(&b, 0x8001);
    CHECK(portal_mdns_receive(&m, b.d, b.n, mac, 40000, &out));
    CHECK_EQ(g16(out.data), 7);
    CHECK_EQ(g16(out.data + 12 + sizeof sumi_wire), 28);
    CHECK_EQ(g16(out.data + 14 + sizeof sumi_wire), 1);
    CHECK_EQ(records(&out, rr, 1), 1);
    check_nsec(&rr[0], 1, 10);

    /* Answers from another port than 5353 are not believed. */
    header(&b, 0, 0x8400, 0, 1, 0, 0);
    bname(&b, "sumi.local");
    a_record(&b, 0x8001, 120, mac);
    CHECK(!portal_mdns_receive(&m, b.d, b.n, mac, 40000, &out));
    CHECK(!strcmp(portal_mdns_held(&m), "sumi.local"));
}

static bool ask_knowing(portal_mdns_t *m, uint32_t ttl, uint32_t address,
                        portal_mdns_packet_t *out)
{
    buf_t b;
    header(&b, 0, 0, 1, 1, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 1);
    b16(&b, 0xc00c);
    a_record(&b, 1, ttl, address);
    return portal_mdns_receive(m, b.d, b.n, mac, 5353, out);
}

static void known_answers(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    ready(&m, "sumi");
    CHECK(!ask_knowing(&m, 120, ip, &out));
    CHECK(!ask_knowing(&m, 60, ip, &out));
    CHECK(ask_knowing(&m, 59, ip, &out));
    CHECK(ask_knowing(&m, 120, mac, &out));
    CHECK_EQ(m.state, PORTAL_MDNS_READY);
    /* Known for A does not answer for AAAA. */
    buf_t b;
    header(&b, 0, 0, 1, 1, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 28);
    b16(&b, 1);
    b16(&b, 0xc00c);
    a_record(&b, 1, 120, ip);
    CHECK(portal_mdns_receive(&m, b.d, b.n, mac, 5353, &out));
    rr_t rr[1];
    CHECK_EQ(records(&out, rr, 1), 1);
    check_nsec(&rr[0], 0x8001, 120);
}

/* --- Conflicts --- */

static void answer_for(portal_mdns_t *m, const char *name, uint32_t address, uint32_t ttl)
{
    buf_t b;
    portal_mdns_packet_t out;
    header(&b, 0, 0x8400, 0, 1, 0, 0);
    bname(&b, name);
    a_record(&b, 0x8001, ttl, address);
    CHECK(!portal_mdns_receive(m, b.d, b.n, mac, 5353, &out));
}

static void conflicts(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK(portal_mdns_time(&m, 0, &out));
    CHECK(portal_mdns_time(&m, 250, &out));
    answer_for(&m, "sumi-2.local", mac, 120);
    CHECK(!strcmp(m.name, "sumi.local"));
    answer_for(&m, "SUMI.local", mac, 120);
    CHECK_EQ(m.state, PORTAL_MDNS_PROBING);
    CHECK(!strcmp(m.name, "sumi-2.local"));
    CHECK_EQ(portal_mdns_wait(&m), 0);
    /* Probing starts over for the new name. */
    CHECK(portal_mdns_time(&m, 0, &out));
    CHECK(!memcmp(out.data + 12, "\6sumi-2\5local", 14));
    CHECK_EQ(g16(out.data + 12 + 14 + 2), 0x8001);

    /* Another device saying goodbye to the name does not take it. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    answer_for(&m, "sumi.local", mac, 0);
    CHECK(!strcmp(m.name, "sumi.local"));
    CHECK_EQ(m.state, PORTAL_MDNS_PROBING);

    /* While probing, any record of the name is someone else's, even one with our address. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    answer_for(&m, "sumi.local", ip, 120);
    CHECK(!strcmp(m.name, "sumi-2.local"));

    /* Once held, a record with our address, or a goodbye, is not a conflict; another address is. */
    ready(&m, "sumi");
    answer_for(&m, "sumi.local", ip, 120);
    answer_for(&m, "sumi.local", mac, 0);
    CHECK_EQ(m.state, PORTAL_MDNS_READY);
    answer_for(&m, "sumi.local", mac, 120);
    CHECK_EQ(m.state, PORTAL_MDNS_PROBING);
    CHECK(!strcmp(m.name, "sumi-2.local"));
    CHECK(portal_mdns_held(&m) == NULL);

    /* Our own packets coming back are never a conflict. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    buf_t b;
    header(&b, 0, 0x8400, 0, 1, 0, 0);
    bname(&b, "sumi.local");
    a_record(&b, 0x8001, 120, ip);
    CHECK(!portal_mdns_receive(&m, b.d, b.n, ip, 5353, &out));
    CHECK(!strcmp(m.name, "sumi.local"));
}

/* Another host's probe for the same name, with its records in the authority section. */
static void probe_from(portal_mdns_t *m, uint32_t address, bool and_aaaa)
{
    buf_t b;
    portal_mdns_packet_t out;
    header(&b, 0, 0, 1, 0, and_aaaa ? 2 : 1, 0);
    bname(&b, "sumi.local");
    b16(&b, 255);
    b16(&b, 0x8001);
    b16(&b, 0xc00c);
    a_record(&b, 1, 120, address);
    if (and_aaaa) {
        b16(&b, 0xc00c);
        b16(&b, 28);
        b16(&b, 1);
        b32(&b, 120);
        b16(&b, 16);
        for (int i = 0; i < 16; i++)
            b8(&b, (uint8_t)i);
    }
    CHECK(!portal_mdns_receive(m, b.d, b.n, mac, 5353, &out));
}

static void tie_breaks(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    uint32_t lower = ip - 1, higher = ip + 1;

    /* Our address is later: we win and carry on. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK(portal_mdns_time(&m, 0, &out));
    probe_from(&m, lower, false);
    CHECK_EQ(m.step, 1);
    CHECK_EQ(portal_mdns_wait(&m), 250);
    CHECK(portal_mdns_time(&m, 250, &out));
    CHECK(portal_mdns_time(&m, 250, &out));
    CHECK(portal_mdns_time(&m, 250, &out));
    CHECK(!strcmp(portal_mdns_held(&m), "sumi.local"));

    /* Theirs is later: wait a second and probe the same name again. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK(portal_mdns_time(&m, 0, &out));
    CHECK(portal_mdns_time(&m, 250, &out));
    probe_from(&m, higher, false);
    CHECK_EQ(m.state, PORTAL_MDNS_PROBING);
    CHECK_EQ(m.step, 0);
    CHECK_EQ(portal_mdns_wait(&m), 1000);
    CHECK(!strcmp(m.name, "sumi.local"));
    CHECK(!portal_mdns_time(&m, 999, &out));
    CHECK(portal_mdns_time(&m, 1, &out));
    CHECK_EQ(g16(out.data + 12 + 12 + 2), 0x8001); /* A first probe again. */
    /* By now the winner holds it and answers: a conflict. */
    answer_for(&m, "sumi.local", higher, 120);
    CHECK(!strcmp(m.name, "sumi-2.local"));

    /* The same address and nothing more: the same data, so no conflict. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK(portal_mdns_time(&m, 0, &out));
    probe_from(&m, ip, false);
    CHECK_EQ(portal_mdns_wait(&m), 250);
    /* The same address and an AAAA as well: their set is longer, so later. */
    probe_from(&m, ip, true);
    CHECK_EQ(portal_mdns_wait(&m), 1000);
    /* A lower address with an AAAA: the A records decide first. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK(portal_mdns_time(&m, 0, &out));
    probe_from(&m, lower, true);
    CHECK_EQ(portal_mdns_wait(&m), 250);

    /* A held name answers other hosts' probes instead. */
    ready(&m, "sumi");
    buf_t b;
    header(&b, 0, 0, 1, 0, 1, 0);
    bname(&b, "sumi.local");
    b16(&b, 255);
    b16(&b, 0x8001);
    b16(&b, 0xc00c);
    a_record(&b, 1, 120, higher);
    CHECK(portal_mdns_receive(&m, b.d, b.n, mac, 5353, &out));
    CHECK_EQ(m.state, PORTAL_MDNS_READY);
    rr_t rr[2];
    CHECK_EQ(records(&out, rr, 2), 2);
    check_a(&rr[0], 0x8001, 120, ip);
}

static void giving_up(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    char want[32];
    for (int n = 2; n <= 9; n++) {
        answer_for(&m, m.name, mac, 120);
        snprintf(want, sizeof want, "sumi-%d.local", n);
        CHECK(!strcmp(m.name, want));
        CHECK_EQ(m.state, PORTAL_MDNS_PROBING);
    }
    /* sumi-9 survives probing and is held. */
    portal_mdns_t kept = m;
    for (int i = 0; i < 4; i++)
        CHECK(portal_mdns_time(&kept, portal_mdns_wait(&kept), &out));
    CHECK(!strcmp(portal_mdns_held(&kept), "sumi-9.local"));
    CHECK(!memcmp(out.data + 12, "\6sumi-9\5local", 14));

    answer_for(&m, "sumi-9.local", mac, 120);
    CHECK_EQ(m.state, PORTAL_MDNS_FAILED);
    CHECK(portal_mdns_held(&m) == NULL);
    CHECK_EQ(portal_mdns_wait(&m), PORTAL_MDNS_NEVER);
    CHECK(!portal_mdns_time(&m, 10000, &out));
    CHECK(!ask(&m, "sumi-9.local", 1, false, 5353, &out));
    CHECK(!ask(&m, "sumi.local", 1, false, 5353, &out));
    CHECK(!portal_mdns_goodbye(&m, &out));
    CHECK_EQ(m.state, PORTAL_MDNS_OFF);
}

static void goodbye(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    ready(&m, "sumi");
    CHECK(portal_mdns_goodbye(&m, &out));
    CHECK(!out.unicast);
    CHECK_EQ(out.address, PORTAL_MDNS_GROUP);
    CHECK_EQ(g16(out.data + 2), 0x8400);
    rr_t rr[1];
    CHECK_EQ(records(&out, rr, 1), 1);
    check_a(&rr[0], 1, 0, ip);
    CHECK_EQ(m.state, PORTAL_MDNS_OFF);
    CHECK(portal_mdns_held(&m) == NULL);
    CHECK(!portal_mdns_goodbye(&m, &out));
    CHECK(!ask(&m, "sumi.local", 1, false, 5353, &out));
    CHECK(!portal_mdns_time(&m, 1000, &out));

    /* A name never announced needs no goodbye. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK(portal_mdns_time(&m, 0, &out));
    CHECK(!portal_mdns_goodbye(&m, &out));
    CHECK_EQ(m.state, PORTAL_MDNS_OFF);
}

static void new_address(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    uint32_t next = ip + 77;
    ready(&m, "sumi");
    portal_mdns_moved(&m, ip);
    CHECK_EQ(m.state, PORTAL_MDNS_READY);
    portal_mdns_moved(&m, next);
    CHECK_EQ(m.state, PORTAL_MDNS_ANNOUNCING);
    CHECK_EQ(portal_mdns_wait(&m), 0);
    rr_t rr[2];
    for (int i = 0; i < 2; i++) {
        CHECK(portal_mdns_time(&m, portal_mdns_wait(&m), &out));
        CHECK_EQ(records(&out, rr, 2), 2);
        check_a(&rr[0], 0x8001, 120, next);
    }
    CHECK_EQ(m.state, PORTAL_MDNS_READY);
    CHECK(ask(&m, "sumi.local", 1, false, 5353, &out));
    CHECK_EQ(records(&out, rr, 2), 2);
    check_a(&rr[0], 0x8001, 120, next);

    /* While probing, the probes carry on with the new address. */
    CHECK(portal_mdns_begin(&m, "sumi", ip));
    CHECK(portal_mdns_time(&m, 0, &out));
    portal_mdns_moved(&m, next);
    CHECK_EQ(m.state, PORTAL_MDNS_PROBING);
    CHECK(portal_mdns_time(&m, 250, &out));
    CHECK_EQ(records(&out, rr, 1), 1);
    check_a(&rr[0], 1, 120, next);
}

/* --- Hostile packets --- */

static bool any(portal_mdns_t *m, const buf_t *b)
{
    portal_mdns_packet_t out;
    return portal_mdns_receive(m, b->d, b->n, mac, 5353, &out);
}

static void hostile(void)
{
    portal_mdns_t m;
    portal_mdns_packet_t out;
    ready(&m, "sumi");
    buf_t b;

    /* Every cut of a good query is refused; only the whole one is answered. */
    header(&b, 0, 0, 1, 1, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 1);
    b16(&b, 0xc00c);
    a_record(&b, 1, 10, ip);
    for (size_t n = 0; n < b.n; n++) {
        buf_t cut = b;
        cut.n = n;
        CHECK(!any(&m, &cut));
    }
    CHECK(any(&m, &b));
    CHECK(!portal_mdns_receive(&m, NULL, 100, mac, 5353, &out));

    /* A pointer to itself. */
    header(&b, 0, 0, 1, 0, 0, 0);
    b16(&b, 0xc00c);
    b16(&b, 1);
    b16(&b, 1);
    CHECK(!any(&m, &b));
    /* Labels that end in a pointer back to their own start. */
    header(&b, 0, 0, 1, 0, 0, 0);
    b8(&b, 4);
    memcpy(b.d + b.n, "sumi", 4);
    b.n += 4;
    b16(&b, 0xc00c);
    b16(&b, 1);
    b16(&b, 1);
    CHECK(!any(&m, &b));
    /* Two pointers to each other, the second in a record. */
    header(&b, 0, 0, 1, 1, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 1);
    size_t second = b.n;
    b16(&b, (uint16_t)(0xc000 | (second + 2)));
    b16(&b, (uint16_t)(0xc000 | second));
    CHECK(!any(&m, &b));
    /* A pointer forward, to a name that is really there. */
    header(&b, 0, 0, 1, 0, 0, 0);
    b16(&b, 0xc000 | 18);
    b16(&b, 1);
    b16(&b, 1);
    bname(&b, "sumi.local");
    CHECK(!any(&m, &b));
    /* A pointer past the end, and one cut in half. */
    header(&b, 0, 0, 1, 0, 0, 0);
    b16(&b, 0xc0ff);
    b16(&b, 1);
    b16(&b, 1);
    CHECK(!any(&m, &b));
    header(&b, 0, 0, 1, 0, 0, 0);
    b8(&b, 0xc0);
    CHECK(!any(&m, &b));
    /* Labels of 64 bytes, and the two label types nobody uses. */
    for (int kind = 0; kind < 3; kind++) {
        header(&b, 0, 0, 1, 0, 0, 0);
        static const uint8_t first[] = {64, 0x40 | 4, 0x80 | 4};
        b8(&b, first[kind]);
        for (int i = 0; i < 64; i++)
            b8(&b, 'a');
        bname(&b, "local");
        b16(&b, 1);
        b16(&b, 1);
        CHECK(!any(&m, &b));
    }
    /* A label of 63 is fine, just not our name. */
    header(&b, 0, 0, 1, 0, 0, 0);
    b8(&b, 63);
    for (int i = 0; i < 63; i++)
        b8(&b, 'a');
    bname(&b, "local");
    b16(&b, 1);
    b16(&b, 1);
    CHECK(!any(&m, &b));
    /* A name of 256 bytes, built from labels of 63 and a pointer, and one of exactly 255. */
    for (int len = 255; len <= 256; len++) {
        header(&b, 0, 0, 2, 0, 0, 0);
        /* The first question: 4 labels make 4 * 64 = 256 bytes and a zero; trim the last. */
        size_t start = b.n;
        int left = len - 1;
        while (left > 0) {
            int label = left - 1 > 63 ? 63 : left - 1;
            b8(&b, (uint8_t)label);
            for (int i = 0; i < label; i++)
                b8(&b, 'a');
            left -= label + 1;
        }
        b8(&b, 0);
        CHECK_EQ(b.n - start, len);
        b16(&b, 1);
        b16(&b, 1);
        /* The second is our name, so the packet is answered only if the first was read. */
        bname(&b, "sumi.local");
        b16(&b, 1);
        b16(&b, 1);
        CHECK_EQ(any(&m, &b), len == 255);
    }
    /* Names made of a label of 63 and a pointer to the name before: the fourth is 257 bytes. */
    for (int chain = 3; chain <= 4; chain++) {
        header(&b, 0, 0, (uint16_t)(chain + 1), 0, 0, 0);
        size_t before = 0;
        for (int q = 0; q < chain; q++) {
            size_t here = b.n;
            b8(&b, 63);
            for (int i = 0; i < 63; i++)
                b8(&b, 'a');
            if (q)
                b16(&b, (uint16_t)(0xc000 | before));
            else
                b8(&b, 0);
            b16(&b, 1);
            b16(&b, 1);
            before = here;
        }
        bname(&b, "sumi.local");
        b16(&b, 1);
        b16(&b, 1);
        CHECK_EQ(any(&m, &b), chain == 3);
    }

    /* Counts larger than the packet. */
    header(&b, 0, 0, 0xffff, 0, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 1);
    CHECK(!any(&m, &b));
    header(&b, 0, 0, 1, 0xffff, 0xffff, 0xffff);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 1);
    CHECK(!any(&m, &b));
    /* A record whose data runs past the end. */
    header(&b, 0, 0, 1, 1, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 1);
    b16(&b, 0xc00c);
    b16(&b, 1);
    b16(&b, 1);
    b32(&b, 120);
    b16(&b, 400);
    b32(&b, ip);
    CHECK(!any(&m, &b));
    /* More questions than are looked at: the first ones still count. */
    header(&b, 0, 0, 40, 0, 0, 0);
    bname(&b, "sumi.local");
    b16(&b, 1);
    b16(&b, 1);
    for (int i = 1; i < 40; i++) {
        b16(&b, 0xc00c);
        b16(&b, 1);
        b16(&b, 1);
    }
    CHECK(any(&m, &b));
    CHECK_EQ(m.state, PORTAL_MDNS_READY);

    /* Noise, and good packets with bytes changed, never break anything. */
    uint32_t seed = 12345;
    for (int round = 0; round < 200000; round++) {
        seed = seed * 1664525u + 1013904223u;
        buf_t r;
        if (round & 1) {
            header(&r, 0, 0, 2, 1, 1, 0);
            bname(&r, "sumi.local");
            b16(&r, 1);
            b16(&r, 0x8001);
            b16(&r, 0xc00c);
            b16(&r, 28);
            b16(&r, 1);
            b16(&r, 0xc00c);
            a_record(&r, 1, 120, ip);
            b16(&r, 0xc00c);
            a_record(&r, 1, 120, mac);
            for (int k = 0; k < 3; k++) {
                seed = seed * 1664525u + 1013904223u;
                r.d[(seed >> 8) % r.n] = (uint8_t)(seed >> 24);
            }
        } else {
            r.n = (seed >> 8) % 128;
            for (size_t i = 0; i < r.n; i++) {
                seed = seed * 1664525u + 1013904223u;
                r.d[i] = (uint8_t)(seed >> 24);
            }
        }
        portal_mdns_t copy = m;
        portal_mdns_receive(&copy, r.d, r.n, mac, (round & 2) ? 5353 : 1234, &out);
        CHECK(out.size <= PORTAL_MDNS_PACKET_MAX);
        portal_mdns_t probing;
        portal_mdns_begin(&probing, "sumi", ip);
        portal_mdns_receive(&probing, r.d, r.n, mac, 5353, &out);
    }
}

int main(void)
{
    bases();
    timing();
    mac_query();
    questions();
    legacy();
    known_answers();
    conflicts();
    tie_breaks();
    giving_up();
    goodbye();
    new_address();
    hostile();
    TEST_END();
}
