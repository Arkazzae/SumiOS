/* Toolkit's service (svc/toolkit.c) through os_request and os_response, on
 * the real job layer, room, tasks, transport, resolver, DHCP client and IPv4
 * stack, over a virtual wire. Behind it is a made-up LAN, written here frame
 * by frame: a neighbour that answers, one that does not, one that sleeps, a
 * gateway with a host behind it, and a DNS server. Every frame the device
 * sends is checked and counted. A USB cable and a tunnel are on the same
 * stack, and nothing may leave there. The Wi-Fi manager is a stand-in;
 * test_wifi_manager.py has the search on the real one.
 *
 * With a file name every answer is written to it, for a reader to check. */
#include <sys/wait.h>
#include <unistd.h>
#include "ip_wire.h"
#include "test.h"
#include "../fiber.h"
#include "../svc/net.h"
#include "../svc/room.h"
#include "../svc/system.h"
#include "../svc/stack.h"
#include "../svc/tasks.h"
#include "../svc/toolkit.h"
#include "../svc/transport.h"
#include "../wifi/system.h"
#include "board/keyboard.h"
#include "direct.h"
#include "radio/radio.h"
#include "sumios/connect.h"
#include "system/services.h"
#include "system/settings.h"

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s at %u ms\n", __FILE__, __LINE__, #cond, now); \
            fflush(stdout);                                            \
            _exit(EXIT_FAILURE);                                       \
        }                                                              \
    } while (0)

#define LAN(n) (0xc0000200u + (n)) /* 192.0.2.n */
#define FAR 0xc6336407u            /* 198.51.100.7 */
enum { DEVICE = 15, GATEWAY = 1, DNS = 53, NEIGHBOUR = 20, MUTE = 40, ASLEEP = 30, ZEROS = 60 };
enum { SHUT = 81, DROPS = 82, HANGS_UP = 83 }; /* ports; the others are open */
static const uint8_t MAC[6] = {2, 0, 0, 0, 0, 0xa};

static uint32_t now = 1000;
static wire_t wire, cable;
static ip_link_t tunnel;
static unsigned tunnelled;
static FILE *answers;

/* ---- The system ------------------------------------------------------------ */

static const char *caller = SVC_TOOLKIT;
static bool genuine = true;
static settings_t settings = {.wifi = true};
static unsigned held, holds;

const char *app_caller(void) { return caller; }
void app_hold(void) {}
void app_release(void) {}
void keyboard_wake(void) {}
const settings_t *settings_current(void) { return &settings; }
void wifi_hold(void) { ++held, ++holds; }
void wifi_release(void) { --held; }
bool svc_wifi_failed(void) { return !svc_net_online(); }
bool direct_app(const char *id) { (void)id; return false; }
int direct_run(direct_t *d) { (void)d; abort(); }
void svc_conn_close(svc_conn_t *c) { c->tcp = -1; }
void tls_clear(tls_client_t *t) { (void)t; }
void erase_bytes(void *memory, size_t count)
{
    volatile uint8_t *p = memory;
    while (count--)
        *p++ = 0;
}

void s3_app_account(int says);
void s3_app_account(int says)
{
    (void)says;
    CHECK(false); /* Its tools have no account. */
}

bool s3_app_account_ask(void);
bool s3_app_account_ask(void)
{
    return false;
}

const char *app_network(size_t *room, bool *official);
const char *app_network(size_t *room, bool *official)
{
    *room = 0;
    *official = genuine;
    return NULL;
}

/* ---- The Wi-Fi manager ------------------------------------------------------ */

static struct {
    bool refuses, joined, searching, searched;
    unsigned asked, joins_in, near_count; /* joins_in: looks until it is joined */
    s3_wifi_net_t net, near[40], loud[15];
    bool heard[15];
} wifi;

bool s3_wifi_system_ask(link_request_t *request)
{
    REQUIRE(!s3_fiber_self() && request->ask == LINK_SCAN);
    REQUIRE(svc_room_stats().leases == 1); /* The job is there first. */
    if (wifi.refuses)
        return false;
    ++wifi.asked;
    wifi.searching = true;
    wifi.searched = false;
    return true;
}

bool s3_wifi_joined(s3_wifi_net_t *out)
{
    if (wifi.joins_in && --wifi.joins_in == 0)
        wifi.joined = true;
    if (wifi.joined)
        *out = wifi.net;
    return wifi.joined;
}

bool s3_wifi_searching(void) { return wifi.searching; }
bool s3_wifi_searched(void) { return wifi.searched; }

bool s3_wifi_near(unsigned i, s3_wifi_net_t *out)
{
    if (i >= wifi.near_count)
        return false;
    *out = wifi.near[i];
    return true;
}

bool s3_wifi_loudest(unsigned channel, s3_wifi_net_t *out)
{
    if (channel >= 15 || !wifi.heard[channel])
        return false;
    *out = wifi.loud[channel];
    return true;
}

static s3_wifi_net_t net(const char *name, unsigned channel, int rssi, unsigned security)
{
    s3_wifi_net_t n = {.channel = (uint8_t)channel, .rssi = (int8_t)rssi, .security = (uint8_t)security};
    n.name.len = (uint8_t)strlen(name);
    memcpy(n.name.bytes, name, n.name.len);
    return n;
}

#ifdef S3_WIFI
enum { SEARCHES = true };
#else
enum { SEARCHES = false };
#endif

/* ---- The LAN ------------------------------------------------------------------ */

typedef enum { RIGHT, IDENTIFIER, SEQUENCE, SENDER, PAYLOAD, SHORTER, LONGER, CHECKSUM, TYPE, CODE, TWICE, FORGES } forge_t;
static struct {
    unsigned arp_delay, echo_delay, dns_delay, tcp_delay;
    forge_t forge;
    bool deaf;      /* The DNS server. */
    unsigned hops;  /* When set, FAR is this many hops away for a trace. */
    unsigned quiet; /* A hop of a trace that answers nothing. */
} lan = {1, 1, 1, 1, RIGHT, false, 0, 0};

/* A domain name as length-prefixed labels, as on the wire. */
static unsigned put_name(uint8_t *p, const char *name)
{
    unsigned at = 0;
    while (*name) {
        unsigned n = 0;
        while (name[n] && name[n] != '.')
            ++n;
        p[at++] = (uint8_t)n;
        memcpy(p + at, name, n);
        at += n;
        name += n + (name[n] == '.');
    }
    p[at++] = 0;
    return at;
}

static struct {
    unsigned arp, echo, syn, rst, magic, dns, other;
} sent;
static uint32_t arp_at[256], first_at; /* When the last request for each neighbour left. */
static bool arp_seen[256];
static uint8_t echo[42], last_magic[200];
static unsigned magic_size, echo_id, echo_sequence;
static uint32_t echo_to;

static struct {
    uint32_t at;
    unsigned size;
    uint8_t frame[700];
} later[32];

static void after(unsigned ms, const uint8_t *frame, unsigned size)
{
    for (unsigned i = 0; i < 32; ++i)
        if (!later[i].size) {
            later[i].at = now + ms;
            later[i].size = size;
            memcpy(later[i].frame, frame, size);
            return;
        }
    REQUIRE(!"room for a frame");
}

static void host_mac(unsigned host, uint8_t mac[6])
{
    static const uint8_t some[5] = {2, 0, 0, 0xc0, 2};
    memcpy(mac, some, 5);
    mac[5] = (uint8_t)host;
    if (host == ZEROS) /* What it says about itself. */
        memset(mac, 0, 6);
}

static void on_arp(const uint8_t *p)
{
    uint8_t f[60] = {0};
    if (p[7] != 1)
        return;
    uint32_t to = wire_be32(p + 24);
    unsigned host = to & 255;
    REQUIRE(to >> 8 == LAN(0) >> 8 && !memcmp(p + 8, MAC, 6) && wire_be32(p + 14) == LAN(DEVICE));
    ++sent.arp;
    /* Never faster than the stack repeats it. */
    REQUIRE(!arp_seen[host] || now - arp_at[host] >= 1000);
    arp_seen[host] = true;
    arp_at[host] = now;
    if (host == ASLEEP || host >= 200)
        return;
    memcpy(f, MAC, 6);
    host_mac(host, f + 6);
    memcpy(f + 12, "\x08\x06\0\1\10\0\6\4\0\2", 10);
    host_mac(host, f + 22);
    wire_put32(f + 28, to);
    memcpy(f + 32, MAC, 6);
    wire_put32(f + 38, LAN(DEVICE));
    after(lan.arp_delay, f, 60);
}

static void on_echo(const uint8_t *f, uint32_t to, const uint8_t *t, unsigned size)
{
    uint8_t reply[700], from[6], body[100];
    if (!t[0])
        return; /* It answered the forged one. */
    ++sent.echo;
    unsigned ttl = f[14 + 8];
    REQUIRE(size == 40 && t[0] == 8 && !t[1] && ttl >= 1);
    memcpy(echo, t, 40);
    echo_id = wire_be16(t + 4);
    echo_sequence = wire_be16(t + 6);
    echo_to = to;
    /* Nothing in it tells one device from another. */
    for (unsigned i = 0; i < 32; ++i)
        REQUIRE(t[8 + i] == i);
    /* A trace: the probe dies at a router that quotes it back, unless this
     * hop is the quiet one, until the TTL reaches the target. */
    if (lan.hops && to == FAR && ttl < lan.hops) {
        if (ttl == lan.quiet)
            return;
        uint8_t err[8 + 20 + 8] = {0}, rmac[6];
        err[0] = 11; /* Time Exceeded. */
        memcpy(err + 8, f + 14, 20);  /* the datagram we sent, header */
        memcpy(err + 8 + 20, t, 8);   /* and the first bytes of the echo */
        wire_put16(err + 2, (uint16_t)~wire_sum(err, sizeof err, 0));
        host_mac(GATEWAY, rmac); /* it arrives by the gateway */
        after(lan.echo_delay, reply, wire_ipv4(reply, MAC, rmac, 0x0a0a0a00u + ttl, LAN(DEVICE), 1,
                                               err, sizeof err));
        return;
    }
    if ((to & 255) == MUTE)
        return;
    memcpy(body, t, 40);
    memset(body + 40, 0, 4);
    body[0] = lan.forge == TYPE ? 8 : 0;
    body[1] = lan.forge == CODE;
    body[5] ^= lan.forge == IDENTIFIER;
    body[7] ^= lan.forge == SEQUENCE;
    body[39] ^= lan.forge == PAYLOAD;
    if (lan.forge == SENDER)
        ++to;
    memcpy(from, f, 6);
    size += lan.forge == LONGER ? 4 : lan.forge == SHORTER ? -4u : 0;
    size = wire_ipv4(reply, MAC, from, to, LAN(DEVICE), 1, body, size);
    if (lan.forge == CHECKSUM)
        reply[14 + 20 + 3] ^= 1;
    after(lan.echo_delay, reply, size);
    if (lan.forge == TWICE)
        after(lan.echo_delay + 1, reply, size);
}

static void on_tcp(const uint8_t *f, uint32_t to, const uint8_t *t)
{
    uint8_t reply[100];
    unsigned port = wire_be16(t + 2), flags = t[13];
    REQUIRE(to >> 8 == LAN(0) >> 8);
    if (flags & 4) {
        ++sent.rst;
        return;
    }
    if (!(flags & 2)) {
        if (flags & 1) /* It says goodbye; so does the host. */
            after(1, reply, wire_tcp(reply, MAC, f, to, port, LAN(DEVICE), wire_be16(t), 1001,
                                     wire_be32(t + 4) + 1, 0x14, 0, NULL, 0, NULL, 0));
        return;
    }
    ++sent.syn;
    if (port == DROPS || (to & 255) == MUTE)
        return;
    uint32_t next = wire_be32(t + 4) + 1;
    unsigned size = wire_tcp(reply, MAC, f, to, port, LAN(DEVICE), wire_be16(t), port == SHUT ? 0 : 1000, next,
                             port == SHUT ? 0x14 : 0x12, 4000, NULL, 0, NULL, 0);
    after(lan.tcp_delay, reply, size);
    if (port == HANGS_UP)
        after(lan.tcp_delay, reply, wire_tcp(reply, MAC, f, to, port, LAN(DEVICE), wire_be16(t), 1001, next, 0x14,
                                             0, NULL, 0, NULL, 0));
}

static void on_dns(const uint8_t *f, const uint8_t *u, unsigned size)
{
    static const struct { const char *name; unsigned code; uint32_t address; } names[] = {
        {"echo.test", 0, LAN(NEIGHBOUR)}, {"far.test", 0, FAR}, {"own.test", 0, LAN(DEVICE)},
        {"gone.test", 3, 0}, {"empty.test", 0, 0}, {"refuses.test", 5, 0},
        {"loop.test", 0, 0x7f000001}, {"all.test", 0, LAN(255)}, {"zero.test", 0, 0x00000001},
    };
    uint8_t m[400], reply[700];
    char name[DNS_NAME + 1];
    size_t end;
    ++sent.dns;
    size -= 8;
    REQUIRE(size < 300 && dns_name(u + 8, size, 12, name, &end));
    if (lan.deaf)
        return;
    memcpy(m, u + 8, size);
    m[2] = 0x81;
    m[3] = 0x83;
    size = (unsigned)end + 4;
    if (wire_be16(m + end) == 12) { /* A PTR query: the name of an address. */
        unsigned a, b, c, d;
        if (sscanf(name, "%u.%u.%u.%u.in-addr.arpa", &a, &b, &c, &d) == 4) {
            uint32_t addr = a | b << 8 | c << 16 | (uint32_t)d << 24;
            for (unsigned i = 0; i < sizeof names / sizeof *names; ++i)
                if (names[i].address == addr && !names[i].code) {
                    m[3] = 0x80;
                    m[7] = 1;
                    memcpy(m + size, "\xc0\x0c\0\x0c\0\1\0\0\0\0", 10);
                    unsigned n = put_name(m + size + 12, names[i].name);
                    wire_put16(m + size + 10, (uint16_t)n);
                    size += 12 + n;
                    break;
                }
        }
        after(lan.dns_delay, reply, wire_udp(reply, MAC, f, LAN(DNS), 53, LAN(DEVICE), wire_be16(u), m, size));
        return;
    }
    for (unsigned i = 0; i < sizeof names / sizeof *names; ++i)
        if (!strcmp(name, names[i].name)) {
            m[3] = (uint8_t)(0x80 | names[i].code);
            if (names[i].address) {
                m[7] = 1;
                memcpy(m + size, "\xc0\x0c\0\1\0\1\0\0\0\0\0\4", 12); /* Never kept. */
                wire_put32(m + size + 12, names[i].address);
                size += 16;
            }
        }
    if (!strcmp(name, "round.test")) { /* An alias of itself. */
        m[3] = 0x80;
        m[7] = 1;
        memcpy(m + size, "\xc0\x0c\0\5\0\1\0\0\0\0\0\2\xc0\x0c", 14);
        size += 14;
    }
    after(lan.dns_delay, reply, wire_udp(reply, MAC, f, LAN(DNS), 53, LAN(DEVICE), wire_be16(u), m, size));
}

static struct { uint32_t mask, router, dns; } offers = {0xffffff00u, LAN(GATEWAY), LAN(DNS)};

static void on_dhcp(const uint8_t *u)
{
    uint8_t m[300] = {2, 1, 6}, reply[700], from[6];
    const uint8_t *p = u + 8;
    memcpy(m + 4, p + 4, 4);
    wire_put32(m + 16, LAN(DEVICE));
    memcpy(m + 28, p + 28, 6);
    memcpy(m + 236, p + 236, 4);
    uint8_t *o = m + 240;
    *o++ = 53, *o++ = 1, *o++ = p[242] == 1 ? 2 : 5;
    const struct { uint8_t code; uint32_t value; } options[] = {
        {54, LAN(GATEWAY)}, {51, 86400}, {1, offers.mask}, {3, offers.router}, {6, offers.dns}};
    for (unsigned i = 0; i < 5; ++i) {
        *o++ = options[i].code, *o++ = 4;
        wire_put32(o, options[i].value);
        o += 4;
    }
    *o = 255;
    host_mac(GATEWAY, from);
    after(1, reply, wire_udp(reply, MAC, from, LAN(GATEWAY), 67, 0xffffffff, 68, m, sizeof m));
}

static void on_frame(const uint8_t *f, unsigned size)
{
    static const uint8_t all[6] = {255, 255, 255, 255, 255, 255};
    REQUIRE(wire_valid(f, size) && !memcmp(f + 6, MAC, 6));
    if (wire_be16(f + 12) == 0x806) {
        on_arp(f + 14);
        return;
    }
    const uint8_t *p = f + 14, *t = p + 20;
    uint32_t to = wire_be32(p + 16);
    unsigned length = wire_be16(p + 2) - 20;
    if (p[9] == 17 && wire_be16(t + 2) == 67) {
        on_dhcp(t);
        return;
    }
    REQUIRE(wire_be32(p + 12) == LAN(DEVICE));
    if (!first_at)
        first_at = now;
    if (p[9] == 17 && wire_be16(t + 2) == 9) {
        REQUIRE(!memcmp(f, all, 6) && to == (LAN(DEVICE) | ~offers.mask));
        ++sent.magic;
        magic_size = length - 8;
        REQUIRE(magic_size <= sizeof last_magic);
        memcpy(last_magic, t + 8, magic_size);
        return;
    }
    /* To the neighbour itself, or to the gateway for anybody else. */
    uint8_t mac[6];
    host_mac(to >> 8 == LAN(0) >> 8 ? to & 255 : GATEWAY, mac);
    REQUIRE(!memcmp(f, mac, 6));
    if (p[9] == 1)
        on_echo(f, to, t, length);
    else if (p[9] == 6)
        on_tcp(f, to, t);
    else if (p[9] == 17 && to == LAN(DNS) && wire_be16(t + 2) == 53)
        on_dns(f, t, length);
    else
        ++sent.other;
}

/* A millisecond of everything. */
static void tick(void)
{
    ++now;
    for (unsigned i = 0; i < 32; ++i)
        if (later[i].size && (int32_t)(now - later[i].at) >= 0) {
            REQUIRE(wire_put(&wire, later[i].frame, later[i].size));
            later[i].size = 0;
        }
    svc_net_run(NULL, now);
    uint8_t frame[WIRE_SIZE];
    unsigned size;
    while ((size = wire_take(&wire, frame)))
        on_frame(frame, size);
    REQUIRE(!cable.submitted && !tunnelled && !sent.other);
}

static void run(unsigned ms)
{
    while (ms--)
        tick();
}

/* ---- Requests ----------------------------------------------------------------- */

static uint8_t *page; /* What the app lends, on the heap, so that it can be freed. */
static char out[OS_RESPONSE_MAX];
static uint32_t asked_at, took;

static int ask(const char *action, const char *input, size_t limit)
{
    asked_at = now;
    first_at = 0;
    memset(&sent, 0, sizeof sent);
    return os_request(action, input, strlen(input), limit);
}

/* The answer to a request: its bytes in `out`, or the error. */
static int wait_answer(void)
{
    int r;
    memset(out, '#', sizeof out);
    for (unsigned i = 0; (r = os_response(out, sizeof out)) == OS_PENDING; ++i) {
        REQUIRE(i < 61000);
        tick();
    }
    took = now - asked_at;
    return r;
}

/* No lease, no hold, no socket in the page, no connection. */
static bool clean(void)
{
    run(2);
    bool ok = !svc_room_stats().leases && !held && svc_stack_busy() == 0;
    for (const ip_udp_t *u = svc_net_stack()->udp; u; u = u->next)
        ok &= (const uint8_t *)u < page || (const uint8_t *)u >= page + 40000;
    return ok;
}

#define ERROR(error, action, input)                              \
    do {                                                         \
        int early = ask(action, input, 1504);                       \
        CHECK_EQ(early == OS_PENDING ? wait_answer() : early, error);  \
        CHECK(clean());                                          \
    } while (0)

static void keep(const char *action, int size)
{
    if (answers)
        fprintf(answers, "%s %d\n%.*s", action, size, size, out);
}

/* The exact answer, and that it fits just so. */
#define ANSWER(text, action, input)                                       \
    do {                                                                  \
        const char *wanted = text;                                         \
        int bytes = (int)strlen(wanted);                                   \
        CHECK_EQ(ask(action, input, strlen(wanted)), OS_PENDING);          \
        CHECK_EQ(wait_answer(), bytes);                                   \
        if (memcmp(out, wanted, strlen(wanted)))                            \
            printf("got %.*s", bytes, out);                               \
        CHECK(!memcmp(out, wanted, strlen(wanted)));                        \
        keep(action, bytes);                                              \
        CHECK(clean());                                                   \
    } while (0)

static bool nothing_sent(void)
{
    return !sent.arp && !sent.echo && !sent.syn && !sent.magic && !sent.dns && !first_at;
}

static void lend(size_t size)
{
    page = malloc(40000);
    REQUIRE(page);
    svc_room_lend(page, size);
}

static bool discard(void *context, unsigned size) { (void)context, (void)size; ++tunnelled; return true; }
static uint8_t *no_buffer(void *context) { static uint8_t frame[1600]; (void)context; return frame; }
static const ip_link_ops_t tunnel_ops = {.buffer = no_buffer, .submit = discard};
static void set_time(void *context, int64_t us) { (void)context, (void)us; }

/* The network from nothing, with the cable first in the list of links, where
 * a route looks first. */
static void connect_all(void)
{
    static const uint8_t seed[32] = {7}, usb[6] = {2, 0, 0, 0, 0, 0xc};
    svc_net_start(seed, set_time, now);
    svc_net_sync(false);
    wire_init(&cable, usb);
    cable.link.private = true;
    REQUIRE(ip_attach(svc_net_stack(), &cable.link));
    ip_configure(svc_net_stack(), &cable.link, 0xcb007101, 0xfffffffc, 0); /* 203.0.113.1/30 */
    wire_init(&wire, MAC);
    REQUIRE(svc_net_attach(&wire.link, now));
    for (unsigned i = 0; i < 20000 && !svc_net_online(); ++i)
        tick();
    REQUIRE(svc_net_online());
    memset(arp_seen, 0, sizeof arp_seen);
    wifi.joined = true;
    wifi.net = net("Attic", 11, -58, S3_WIFI_WPA2);
}

static void detach(void)
{
    wifi.joined = false;
    svc_net_detach();
    memset(arp_seen, 0, sizeof arp_seen);
    memset(later, 0, sizeof later);
}

static void attach(void)
{
    REQUIRE(svc_net_attach(&wire.link, now));
    for (unsigned i = 0; i < 20000 && !svc_net_online(); ++i)
        tick();
    REQUIRE(svc_net_online());
    wifi.joined = true;
}

/* ---- Cases ---------------------------------------------------------------------- */

static void inputs(void)
{
    static const char *const bad[][2] = {
        {"signal", "x"}, {"dns", ""}, {"dns", "192.0.2.15"}, {"dns", "-name.test"}, {"dns", "a..b"},
        {"info", "x"}, {"scan", "\t"}, {"ping", ""}, {"ping", "."}, {"ping", "192.0.2"}, {"ping", "192.0.2.256"},
        {"ping", "192.0.2.020"}, {"ping", "192.0.2.20."}, {"ping", "1"}, {"ping", "192.0.2.20.5"}, {"ping", "a b"},
        {"ping", " 192.0.2.20"}, {"ping", "-a.test"}, {"ping", "a..test"}, {"ping", "\xc3\xa9.test"},
        {"ports", ""}, {"ports", "192.0.2.20"}, {"ports", "192.0.2.20\t"}, {"ports", "192.0.2.20\t0"},
        {"ports", "192.0.2.20\t65536"}, {"ports", "192.0.2.20\t080"}, {"ports", "192.0.2.20\t80 "},
        {"ports", "192.0.2.20\t81\t80"}, {"ports", "192.0.2.20\t80\t112"}, {"ports", "192.0.2.20\t80\t"},
        {"ports", "192.0.2.20\t80\t81\t82"}, {"ports", "192.0.2.20 80"}, {"ports", "echo.test\t80"},
        {"ports", "192.0.2.20\t-1"}, {"ports", "192.0.2.20\t4294967376"}, {"ports", "4294967488.0.2.20\t80"},
        {"wake", ""}, {"wake", "02:00:00:c0:02:1"}, {"wake", "02:00:00:c0:02:14:"}, {"wake", "02-00-00-c0-02-14"},
        {"wake", "02:00:00:c0:02:1g"}, {"wake", "020000c00214"}, {"wake", "02:00:00:c0:02 14"},
    };
    unsigned was = holds;
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; ++i) {
        int e = ask(bad[i][0], bad[i][1], 1504);
        if (e != OS_TOO_LARGE)
            printf("%s '%s': %d\n", bad[i][0], bad[i][1], e);
        CHECK_EQ(e, OS_TOO_LARGE);
        CHECK(!svc_room_stats().leases);
    }
    char text[300];
    memset(text, 'a', sizeof text);
    for (unsigned i = 60; i < 260; i += 60)
        text[i] = '.';
    text[255] = 0;
    CHECK_EQ(ask("ping", text, 64), OS_TOO_LARGE);
    CHECK_EQ(os_request("ping", "a\0b", 3, 64), OS_TOO_LARGE);
    static const char *const unknown[] = {"list", "inf", "infos", "port", "wakes", "save", "play"};
    for (unsigned i = 0; i < sizeof unknown / sizeof *unknown; ++i)
        CHECK_EQ(ask(unknown[i], "", 64), OS_DENIED);
    CHECK_EQ(ask("wake", "03:00:00:c0:02:14", 64), OS_DENIED);
    CHECK_EQ(ask("wake", "ff:ff:ff:ff:ff:ff", 64), OS_DENIED);
    CHECK_EQ(ask("wake", "00:00:00:00:00:00", 64), OS_DENIED);
    run(200);
    CHECK(clean() && nothing_sent());
    CHECK(holds == was && !wifi.asked);
    /* One request at a time, whatever it is. */
    CHECK_EQ(ask("ping", "192.0.2.40", 64), OS_PENDING);
    CHECK_EQ(os_request("info", "", 0, 200), OS_IN_USE);
    CHECK_EQ(os_request("scan", "", 0, 1504), SEARCHES ? OS_IN_USE : OS_OFFLINE);
    CHECK(!wifi.asked);
    CHECK_EQ(os_request("ping", "192.0.2.20", 10, 64), OS_IN_USE);
    CHECK_EQ(wait_answer(), (int)strlen("192.0.2.40\t-\t02:00:00:c0:02:28\n"));
    CHECK(clean());
}

static void pings(void)
{
    ANSWER("192.0.2.20\t1\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    CHECK(sent.arp == 1 && sent.echo == 1 && echo_to == LAN(NEIGHBOUR));
    CHECK(first_at - asked_at >= 50); /* The pause. */
    unsigned id = echo_id, sequence = echo_sequence;
    lan.echo_delay = 37;
    ANSWER("192.0.2.20\t37\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    CHECK(!sent.arp && sent.echo == 1); /* It is known by now. */
    CHECK(id != echo_id && sequence != echo_sequence);
    /* Names, and somebody behind the gateway: his MAC is not the gateway's. */
    ANSWER("192.0.2.20\t37\t02:00:00:c0:02:14\n", "ping", "echo.test");
    ANSWER("192.0.2.20\t37\t02:00:00:c0:02:14\n", "ping", "Echo.Test.");
    ANSWER("198.51.100.7\t37\t\n", "ping", "198.51.100.7");
    ANSWER("198.51.100.7\t37\t\n", "ping", "far.test");
    CHECK_EQ(sent.dns, 1);
    /* Ours: nobody has to be asked. */
    ANSWER("192.0.2.15\t0\t\n", "ping", "192.0.2.15");
    CHECK(nothing_sent());
    ANSWER("192.0.2.15\t0\t\n", "ping", "own.test");
    CHECK(sent.dns == 1 && !sent.echo);
    /* The time counts from the echo and not from the neighbour request. */
    detach(); /* The stack forgets its neighbours. */
    attach();
    lan.arp_delay = 700;
    ANSWER("192.0.2.20\t37\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    CHECK(took >= 787 && took < 800);
    /* Both have to happen within 2 s. */
    detach();
    attach();
    lan.echo_delay = 1400;
    ANSWER("192.0.2.20\t-\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    CHECK(took >= 2050 && took < 2060 && sent.echo == 1);
    lan.arp_delay = 1;
    ANSWER("192.0.2.20\t1400\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    lan.echo_delay = 1999;
    ANSWER("192.0.2.20\t1999\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    lan.echo_delay = 2000;
    ANSWER("192.0.2.20\t-\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    lan.echo_delay = 2100; /* After the end, and the next one takes no notice. */
    ANSWER("192.0.2.20\t-\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    lan.echo_delay = 900;
    ANSWER("192.0.2.20\t900\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    lan.echo_delay = 1;
    ANSWER("192.0.2.40\t-\t02:00:00:c0:02:28\n", "ping", "192.0.2.40");
    ANSWER("192.0.2.60\t1\t\n", "ping", "192.0.2.60");
    /* Asleep: one request a second and no echo. */
    ANSWER("192.0.2.30\t-\t\n", "ping", "192.0.2.30");
    CHECK(sent.arp >= 2 && sent.arp <= 3 && !sent.echo);
    /* An answer never comes cut. */
    CHECK_EQ(ask("ping", "192.0.2.20", 30), OS_PENDING);
    CHECK_EQ(wait_answer(), OS_TOO_LARGE);
    ERROR(OS_DENIED, "ping", "192.0.2.255");
    ERROR(OS_DENIED, "ping", "255.255.255.255");
    ERROR(OS_DENIED, "ping", "224.0.0.1");
    ERROR(OS_DENIED, "ping", "239.1.2.3");
    ERROR(OS_DENIED, "ping", "127.0.0.1");
    ERROR(OS_DENIED, "ping", "0.0.0.0");
    ERROR(OS_DENIED, "ping", "0.1.2.3");
    CHECK(nothing_sent());
    ERROR(OS_DENIED, "ping", "loop.test");
    ERROR(OS_DENIED, "ping", "all.test");
    ERROR(OS_DENIED, "ping", "zero.test");
    CHECK(!sent.echo);
    ERROR(OS_FAILED_REQUEST, "ping", "gone.test");
    ERROR(OS_FAILED_REQUEST, "ping", "empty.test");
    ERROR(OS_FAILED_REQUEST, "ping", "round.test");
    ERROR(OS_DENIED, "ping", "refuses.test");
    lan.deaf = true;
    ERROR(OS_DENIED, "ping", "echo.test");
    CHECK(took > 3000 && took < 20000);
    lan.deaf = false;
}

/* A reply counts only when all of it is right. */
static void forged(void)
{
    for (forge_t f = IDENTIFIER; f < FORGES; ++f) {
        lan.forge = f;
        if (f == TWICE)
            ANSWER("192.0.2.20\t1\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
        else
            ANSWER("192.0.2.20\t-\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
        CHECK_EQ(sent.echo, 1);
    }
    lan.forge = RIGHT;
}

static void knocks(void)
{
    ANSWER("open", "ports", "192.0.2.20\t80");
    CHECK(sent.syn == 1 && first_at - asked_at >= 50);
    run(6000);
    ANSWER("closed", "ports", "192.0.2.20\t81");
    ANSWER("open", "ports", "192.0.2.20\t83");
    ANSWER("silent", "ports", "192.0.2.20\t82");
    CHECK(took >= 1050 && took < 1060);
    /* A range answers a line each, in order. */
    ANSWER("80\topen\n81\tclosed\n", "ports", "192.0.2.20\t80\t81");
    ANSWER("silent", "ports", "192.0.2.30\t80");
    CHECK(!sent.syn);
    ANSWER("open", "ports", "192.0.2.1\t65535");
    lan.tcp_delay = 990;
    ANSWER("open", "ports", "192.0.2.20\t1");
    lan.tcp_delay = 1010; /* Later is silent, and nobody listens any more. */
    ANSWER("silent", "ports", "192.0.2.20\t1");
    lan.tcp_delay = 1;
    run(3000);
    ERROR(OS_FAILED_REQUEST, "ports", "192.0.2.15\t80");
    static const char *const others[] = {"192.0.2.0\t80", "192.0.2.255\t80", "192.0.3.1\t80", "198.51.100.7\t80",
                                         "203.0.113.2\t80", "127.0.0.1\t80", "0.0.0.0\t80", "255.255.255.255\t80",
                                         "224.0.0.1\t80", "192.0.1.20\t80"};
    for (unsigned i = 0; i < sizeof others / sizeof *others; ++i) {
        ERROR(OS_DENIED, "ports", others[i]);
        CHECK(nothing_sent());
    }
    /* All connections taken by others. */
    int a = svc_tcp_open("192.0.2.40", 1), b = svc_tcp_open("192.0.2.40", 2);
    CHECK(a >= 0 && b >= 0);
    run(100);
    CHECK_EQ(ask("ports", "192.0.2.20\t80", 64), OS_PENDING);
    CHECK_EQ(wait_answer(), OS_IN_USE);
    CHECK_EQ(svc_stack_busy(), 2);
    svc_tcp_close(a);
    svc_tcp_close(b);
    CHECK(clean());
}

static void names_only(void)
{
    ANSWER("198.51.100.7\n", "dns", "Far.Test.");
    CHECK(sent.dns == 1 && !sent.echo && !sent.syn);
    ERROR(OS_FAILED_REQUEST, "dns", "gone.test");
    CHECK(!sent.echo && !sent.syn);
    CHECK_EQ(ask("dns", "own.test", 3), OS_PENDING);
    CHECK_EQ(wait_answer(), OS_TOO_LARGE);
    CHECK(clean());
}

static void reverses(void)
{
    /* The name of an address, and a dash when the address has none. */
    ANSWER("echo.test", "lookup", "192.0.2.20");
    ANSWER("-", "lookup", "192.0.2.21");
    /* A name is not an address, and an address must be whole and alone. */
    ERROR(OS_TOO_LARGE, "lookup", "");
    ERROR(OS_TOO_LARGE, "lookup", "echo.test");
    ERROR(OS_TOO_LARGE, "lookup", "192.0.2");
    ERROR(OS_TOO_LARGE, "lookup", "192.0.2.20\t");
}

static void sweeps(void)
{
    /* A narrow subnet, 192.0.2.0/27, so the walk is short: hosts .1 to .30,
     * and all answer but ourselves and the one that sleeps. */
    offers.mask = 0xffffffe0u;
    detach();
    attach();
    char want[900];
    unsigned w = 0;
    for (unsigned h = 1; h <= 30; ++h)
        if (h != DEVICE && h != ASLEEP)
            w += (unsigned)snprintf(want + w, sizeof want - w, "192.0.2.%u\t02:00:00:c0:02:%02x\n", h, h);
    ANSWER(want, "sweep", "");
    /* Wider than a /24 is too much to walk a host at a time. */
    offers.mask = 0xfffffe00u;
    detach();
    attach();
    ERROR(OS_FAILED_REQUEST, "sweep", "");
    offers.mask = 0xffffff00u;
    detach();
    attach();
    ERROR(OS_TOO_LARGE, "sweep", "x");
}

static void traces(void)
{
    lan.hops = 3; /* The target is three hops away. */
    ANSWER("1\t10.10.10.1\n2\t10.10.10.2\n3\t198.51.100.7\n", "trace", "198.51.100.7");
    ANSWER("1\t10.10.10.1\n2\t10.10.10.2\n3\t198.51.100.7\n", "trace", "far.test");
    /* A hop that answers nothing within a second is a star. */
    lan.quiet = 2;
    ANSWER("1\t10.10.10.1\n2\t*\n3\t198.51.100.7\n", "trace", "198.51.100.7");
    lan.quiet = 0;
    lan.hops = 0;
    /* A neighbour answers at the first hop. */
    ANSWER("1\t192.0.2.20\n", "trace", "192.0.2.20");
    /* Ourselves, the broadcast, and addresses that are nobody's are refused. */
    ERROR(OS_DENIED, "trace", "192.0.2.15");
    ERROR(OS_DENIED, "trace", "192.0.2.255");
    ERROR(OS_DENIED, "trace", "127.0.0.1");
    ERROR(OS_DENIED, "trace", "224.0.0.1");
}

/* Our own subnet through a tunnel, or on the cable: Toolkit does not go there. */
static void other_ways(void)
{
    ip_stack_t *s = svc_net_stack();
    /* The cable's place, as the stack has two. */
    ip_detach(s, &cable.link);
    tunnel = (ip_link_t){.ops = &tunnel_ops, .tunnel = true, .up = true, .mtu = 1420};
    REQUIRE(ip_attach(s, &tunnel));
    ip_configure(s, &tunnel, 0xcb007141, 0xffffff00, LAN(0));
    svc_stack_tunnel(&tunnel);
    ERROR(OS_DENIED, "ports", "192.0.2.20\t80");
    CHECK(nothing_sent());
    ANSWER("192.0.2.20\t1\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    ANSWER("sent", "wake", "02:00:00:c0:02:1e");
    /* Somebody far away whom the tunnel would take. */
    ip_configure(s, &tunnel, 0xcb007141, 0xffffff00, FAR & 0xffffff00);
    ANSWER("198.51.100.7\t1\t\n", "ping", "198.51.100.7");
    svc_stack_tunnel(NULL);
    ip_detach(s, &tunnel);
    REQUIRE(ip_attach(s, &cable.link));
    ip_configure(s, &cable.link, LAN(200), 0xffffff00, 0);
    ERROR(OS_DENIED, "ports", "192.0.2.20\t80");
    CHECK(nothing_sent());
    ANSWER("192.0.2.20\t1\t02:00:00:c0:02:14\n", "ping", "192.0.2.20");
    ANSWER("sent", "wake", "02:00:00:c0:02:1e");
    ip_configure(s, &cable.link, 0xcb007101, 0xfffffffc, 0);
}

static void wakes(void)
{
    static const uint8_t mac[6] = {2, 0xab, 0xcd, 0xef, 0, 0x1e};
    ANSWER("sent", "wake", "02:ab:CD:ef:00:1e");
    CHECK(sent.magic == 1 && !sent.arp && first_at - asked_at >= 50);
    CHECK_EQ(magic_size, 102);
    for (unsigned i = 0; i < 102; ++i)
        CHECK_EQ(last_magic[i], i < 6 ? 255 : mac[i % 6]);
    /* A link with no room, and room again after a while, or not. */
    CHECK_EQ(ask("wake", "02:ab:cd:ef:00:1e", 4), OS_PENDING);
    wire.busy = true;
    run(500);
    CHECK(os_response(out, sizeof out) == OS_PENDING && !sent.magic);
    wire.busy = false;
    CHECK_EQ(wait_answer(), 4);
    CHECK(sent.magic == 1 && took <= 560);
    wire.busy = true;
    CHECK_EQ(ask("wake", "02:ab:cd:ef:00:1e", 4), OS_PENDING);
    CHECK_EQ(wait_answer(), OS_IN_USE);
    CHECK(took >= 1050 && took < 1120);
    CHECK_EQ(ask("ping", "192.0.2.20", 64), OS_PENDING);
    CHECK_EQ(wait_answer(), (int)strlen("192.0.2.20\t-\t02:00:00:c0:02:14\n"));
    CHECK(took >= 2050 && took < 2060);
    wire.busy = false;
    CHECK(clean() && !sent.echo);
    CHECK_EQ(ask("wake", "02:ab:cd:ef:00:1e", 3), OS_PENDING);
    CHECK_EQ(wait_answer(), OS_TOO_LARGE);
}

static void about_us(void)
{
#define REST "address\t192.0.2.15\nmask\t255.255.255.0\ngateway\t192.0.2.1\ndns\t192.0.2.53\n"
#ifdef S3_WIFI
    ANSWER("name\tAttic\nrssi\t-58\nchannel\t11\nsecurity\twpa2\n" REST, "info", "");
    CHECK(nothing_sent());
    ANSWER("-58", "signal", "");
    CHECK(nothing_sent());
    /* It may have any bytes, and here each of the words. */
    static const char *const words[] = {"open", "wep", "wpa", "wpa2", "wpa3", "other"};
    for (unsigned i = 0; i < 6; ++i) {
        char want[200];
        wifi.net = net("a\tb\n\x7f\xff" "c\xc2\x9b", 1 + i, -(int)i, i);
        snprintf(want, sizeof want, "name\ta b  c \nrssi\t%d\nchannel\t%u\nsecurity\t%s\n" REST, -(int)i, 1 + i, words[i]);
        ANSWER(want, "info", "");
    }
    wifi.net = net("\xff\xfe", 14, -127, S3_WIFI_OTHER);
    ANSWER("name\t\nrssi\t-127\nchannel\t14\nsecurity\tother\n" REST, "info", "");
    wifi.net = net("0123456789abcdef0123456789abcdef", 14, -127, S3_WIFI_OTHER);
    ANSWER("name\t0123456789abcdef0123456789abcdef\nrssi\t-127\nchannel\t14\nsecurity\tother\n" REST, "info", "");
    CHECK_EQ(ask("info", "", 100), OS_PENDING);
    CHECK_EQ(wait_answer(), OS_TOO_LARGE);
    wifi.net = net("Attic", 11, -58, S3_WIFI_WPA2);
    /* The manager notices its address a moment later, or never. */
    wifi.joined = false;
    ERROR(OS_OFFLINE, "signal", "");
    CHECK(took < 100);
    wifi.joins_in = 400;
    ANSWER("name\tAttic\nrssi\t-58\nchannel\t11\nsecurity\twpa2\n" REST, "info", "");
    CHECK(took > 100 && took < 500);
    wifi.joined = false;
    ERROR(OS_OFFLINE, "info", "");
    CHECK(took >= 1000 && took < 1100);
    wifi.joined = true;
#else
    ERROR(OS_OFFLINE, "info", "");
    ERROR(OS_OFFLINE, "signal", "");
#endif
}

#ifdef S3_WIFI
static void searches(void)
{
    /* Two of a channel, a louder one there, one as loud, and a channel with
     * nothing but unnamed ones. */
    wifi.near_count = 3;
    wifi.near[0] = net("Attic", 11, -40, S3_WIFI_WPA2);
    wifi.near[1] = net("Cellar", 1, -60, S3_WIFI_OPEN);
    wifi.near[2] = net("Barn", 1, -70, S3_WIFI_WEP);
    memset(wifi.heard, 0, sizeof wifi.heard);
    wifi.heard[1] = wifi.heard[11] = wifi.heard[6] = wifi.heard[14] = true;
    wifi.loud[1] = net("", 1, -50, S3_WIFI_WPA3);
    wifi.loud[11] = net("", 11, -40, S3_WIFI_WPA2);
    wifi.loud[6] = net("", 6, -90, S3_WIFI_OTHER);
    wifi.loud[14] = net("", 14, -127, S3_WIFI_WPA);
    unsigned was = wifi.asked;
    CHECK_EQ(ask("scan", "", 1504), OS_PENDING);
    CHECK_EQ(wifi.asked, was + 1);
    run(2100);
    CHECK_EQ(os_response(out, sizeof out), OS_PENDING);
    wifi.searching = false;
    wifi.searched = true;
    const char *want = "11\t-40\twpa2\tAttic\n1\t-50\twpa3\t\n1\t-60\topen\tCellar\n1\t-70\twep\tBarn\n"
                       "6\t-90\tother\t\n14\t-127\twpa\t\n";
    CHECK_EQ(wait_answer(), (int)strlen(want));
    CHECK(!memcmp(out, want, strlen(want)));
    keep("scan", (int)strlen(want));
    CHECK(clean() && nothing_sent());
    /* The largest: 32 lines of 47 bytes, and never one more. */
    memset(wifi.heard, 0, sizeof wifi.heard);
    wifi.near_count = 40;
    for (unsigned i = 0; i < 40; ++i) {
        char name[33];
        snprintf(name, sizeof name, "%02u%030d", i, 0);
        wifi.near[i] = net(name, 14, -100 - (int)i % 28, S3_WIFI_OTHER);
        wifi.near[i].rssi = -127;
    }
    for (int cut = 0; cut < 2; ++cut) {
        CHECK_EQ(ask("scan", "", 1504 - (size_t)cut), OS_PENDING);
        wifi.searching = false;
        wifi.searched = true;
        CHECK_EQ(wait_answer(), cut ? OS_TOO_LARGE : 1504);
        if (!cut)
            keep("scan", 1504);
    }
    CHECK(clean());
    /* Nothing at all was heard. */
    wifi.near_count = 0;
    CHECK_EQ(ask("scan", "", 1504), OS_PENDING);
    wifi.searching = false;
    wifi.searched = true;
    CHECK_EQ(wait_answer(), 0);
    CHECK(clean());
    /* It ended with nothing, or does not end. */
    CHECK_EQ(ask("scan", "", 1504), OS_PENDING);
    wifi.searching = false;
    CHECK_EQ(wait_answer(), OS_OFFLINE);
    CHECK_EQ(ask("scan", "", 1504), OS_PENDING);
    CHECK_EQ(wait_answer(), OS_OFFLINE);
    CHECK(took >= 20000 && took < 20010);
    wifi.searching = false;
    CHECK(clean());
    /* Refused, or Wi-Fi is off: no job stays. */
    wifi.refuses = true;
    CHECK_EQ(ask("scan", "", 1504), OS_OFFLINE);
    CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
    CHECK(clean());
    wifi.refuses = false;
    settings.wifi = false;
    was = wifi.asked;
    CHECK_EQ(ask("scan", "", 1504), OS_OFFLINE);
    settings.wifi = true;
    CHECK(clean() && wifi.asked == was);
}
#endif

static const char *const all[][2] = {
    {"info", ""}, {"scan", ""}, {"ping", "192.0.2.40"}, {"ping", "echo.test"}, {"ports", "192.0.2.20\t82"},
    {"ports", "192.0.2.30\t80"}, {"wake", "02:00:00:c0:02:1e"},
    {"dns", "far.test"}, {"signal", ""},
};
enum { ALL = sizeof all / sizeof *all };

static void offline(void)
{
    /* Before a link, and with Wi-Fi off. */
    for (int off = 0; off < 2; ++off) {
        if (off)
            settings.wifi = false;
        else
            detach();
        for (unsigned i = 0; i < ALL; ++i) {
            if (!off && i == 1)
                continue; /* A search needs no link. */
            ERROR(OS_OFFLINE, all[i][0], all[i][1]);
            CHECK(nothing_sent() && took < 1200);
        }
        if (off)
            settings.wifi = true;
        else
            attach();
    }
    /* The link goes in the middle, in every stage. */
    lan.dns_delay = 30;
    for (unsigned i = 2; i < ALL; ++i)
        for (unsigned ms = 0; ms < 1000; ms += i == 6 ? 7 : 23) {
            CHECK_EQ(ask(all[i][0], all[i][1], 64), OS_PENDING);
            run(ms);
            if (svc_room_stats().leases && os_response(out, sizeof out) == OS_PENDING) {
                detach();
                CHECK_EQ(wait_answer(), OS_OFFLINE);
                attach();
            }
            CHECK(clean());
        }
    lan.dns_delay = 1;
}

/* Asking and cancelling, in every stage: nothing goes on, nothing floods. */
static void cancelled(void)
{
    lan.dns_delay = 30;
    lan.echo_delay = 100;
    for (unsigned i = 0; i < ALL; ++i)
        for (unsigned ms = 0; ms < 400; ms += 13)
            for (int how = 0; how < 3; ++how) {
                if (i < 2 && !SEARCHES)
                    continue;
                genuine = true;
                CHECK_EQ(ask(all[i][0], i == 2 ? "192.0.2.20" : all[i][1], 1504), OS_PENDING);
                run(ms);
                unsigned echoes = sent.echo, knocks = sent.syn, magic = sent.magic, queries = sent.dns;
                if (how == 0) {
                    os_cancel();
                } else if (how == 1) {
                    connect_end_app(); /* As s3_app_close. */
                    genuine = false;
                } else {
                    genuine = false; /* And the next request finds it so. */
                    CHECK_EQ(os_request("info", "", 0, 200), OS_DENIED);
                }
                CHECK(!svc_room_stats().leases && !held);
                CHECK_EQ(os_response(out, sizeof out), OS_FAILED_REQUEST);
                run(150);
                CHECK(clean());
                CHECK(sent.echo == echoes && sent.syn == knocks && sent.magic == magic && sent.dns == queries);
                genuine = true;
                wifi.searching = false;
            }
    lan.dns_delay = lan.echo_delay = 1;
    /* An app that cancels before the pause is over sends nothing, ever. */
    memset(&sent, 0, sizeof sent);
    for (unsigned i = 0; i < 300; ++i) {
        CHECK_EQ(ask(all[2 + i % 5][0], all[2 + i % 5][1], 64), OS_PENDING);
        run(i % 50);
        CHECK(nothing_sent());
        os_cancel();
    }
    /* One that waits just long enough: 20 echoes a second. */
    unsigned echoes = 0;
    uint32_t from = now;
    while (now - from < 2000) {
        CHECK_EQ(ask("ping", "192.0.2.20", 64), OS_PENDING);
        while (!sent.echo)
            tick();
        os_cancel();
        ++echoes;
    }
    CHECK(echoes <= 40);
    /* on_arp sees to it that a sleeping neighbour is not asked more often. */
    run(5000);
    unsigned requests = 0;
    for (from = now; now - from < 5000;) {
        CHECK_EQ(ask("ping", "192.0.2.30", 64), OS_PENDING);
        run(60);
        requests += sent.arp;
        os_cancel();
    }
    CHECK(requests >= 4 && requests <= 6);
    CHECK(clean());
}

/* The id without the verdict: nothing is started, held, asked for or sent. */
static void foreign(void)
{
    genuine = false;
    unsigned was = holds, searches = wifi.asked;
    for (unsigned i = 0; i < ALL; ++i) {
        CHECK_EQ(ask(all[i][0], all[i][1], 1504), OS_DENIED);
        CHECK_EQ(svc_room_stats().leases, 0);
        run(200);
        CHECK(nothing_sent() && clean());
    }
    CHECK(holds == was && wifi.asked == searches);
    genuine = true;
    caller = "toolbox";
    CHECK_EQ(ask("ping", "192.0.2.20", 64), OS_DENIED);
    caller = SVC_TOOLKIT;
}

/* No room for a job, or all of it held for a large app. */
static void no_room(void)
{
    CHECK(svc_room_recall());
    CHECK_EQ(ask("ping", "192.0.2.20", 64), OS_FAILED_REQUEST);
    CHECK_EQ(ask("scan", "", 1504), SEARCHES ? OS_FAILED_REQUEST : OS_OFFLINE);
    svc_room_lend(page, 1024);
    CHECK_EQ(ask("ping", "192.0.2.20", 2048), OS_FAILED_REQUEST);
    CHECK(svc_room_recall());
    svc_tasks_hold(true, NULL);
    CHECK_EQ(ask("ping", "192.0.2.20", 64), OS_OFFLINE);
    svc_tasks_hold(false, NULL);
    svc_room_lend(page, 40000);
    CHECK(clean() && nothing_sent());
}

/* A smaller subnet, and a lease for one address, which has nobody around. */
static void subnets(void)
{
    detach();
    offers.mask = 0xffffffe0; /* 192.0.2.0 to 192.0.2.31 */
    attach();
    ERROR(OS_DENIED, "ports", "192.0.2.40\t80");
    ERROR(OS_DENIED, "ports", "192.0.2.31\t80");
    ERROR(OS_DENIED, "ping", "192.0.2.31");
    CHECK(nothing_sent());
    ANSWER("open", "ports", "192.0.2.20\t80");
    ANSWER("sent", "wake", "02:00:00:c0:02:1e");
    run(6000);
    detach();
    offers.mask = 0xffffffff; /* It has no gateway, so nobody is online. */
    REQUIRE(svc_net_attach(&wire.link, now));
    run(3000);
    ERROR(OS_OFFLINE, "wake", "02:00:00:c0:02:1e");
    ERROR(OS_OFFLINE, "ports", "192.0.2.20\t80");
    CHECK(nothing_sent());
    detach();
    offers.mask = 0xffffff00;
    attach();
}

/* ---- A worker that broke ----------------------------------------------------- */

/* Its stack ran over in the middle of `action`. The app closes and its memory
 * is freed. Then the reply arrives, and the stack must not know the socket. */
static void broken(const char *action, const char *input)
{
    connect_all();
    lend(40000);
    lan.echo_delay = lan.dns_delay = lan.tcp_delay = 300;
    REQUIRE(ask(action, input, 64) == OS_PENDING);
    while (!sent.echo && !sent.dns && !sent.syn)
        tick();
    run(5);
    s3_fiber_t *worker = NULL;
    for (unsigned i = 0; i < SVC_TASKS; ++i)
        if (svc_task(i) && svc_task(i)->state == S3_FIBER_PARKED)
            worker = (s3_fiber_t *)(uintptr_t)svc_task(i);
    REQUIRE(worker);
    worker->stack[0] ^= 0xff;
    s3_fiber_cancel(worker);
    run(1);
    REQUIRE(worker->state == S3_FIBER_BROKEN);
    connect_end_app();
    REQUIRE(svc_room_recall());
    REQUIRE(!svc_room_stats().leases);
    free(page);
    run(1000);
    REQUIRE(svc_net_online());
    /* The next app finds everything free but a connection of the worker's:
     * the transport cannot know whose it was. */
    lend(40000);
    lan.echo_delay = lan.dns_delay = lan.tcp_delay = 1;
    REQUIRE(svc_stack_busy() == !strcmp(action, "ports"));
    REQUIRE(ask("ports", "192.0.2.20\t80", 64) == OS_PENDING && wait_answer() == 4);
    REQUIRE(ask("ping", "192.0.2.20", 64) == OS_PENDING && wait_answer() > 0);
    run(10000);
    REQUIRE(svc_stack_busy() == !strcmp(action, "ports"));
    svc_stack_drop();
}

/* Each in a process of its own, as a broken fiber's thread stays for good. */
static void broken_workers(void)
{
    static const char *const cases[][2] = {
        {"ping", "192.0.2.20"}, {"ping", "echo.test"}, {"ports", "192.0.2.20\t82"}};
    for (unsigned i = 0; i < 3; ++i) {
        fflush(NULL);
        pid_t child = fork();
        if (!child) {
            broken(cases[i][0], cases[i][1]);
            fflush(NULL);
            _exit(test_failures != 0);
        }
        int status = -1;
        CHECK(child > 0 && waitpid(child, &status, 0) == child);
        if (status)
            printf("a broken worker in %s %s: %d\n", cases[i][0], cases[i][1], status);
        CHECK_EQ(status, 0);
    }
}

int main(int argc, char **argv)
{
    broken_workers(); /* Before a thread of this process. */
    if (argc > 1)
        answers = fopen(argv[1], "wb");
    connect_all();
    lend(40000);
    inputs();
    about_us();
    names_only();
    pings();
    forged();
    knocks();
    reverses();
    sweeps();
    traces();
    wakes();
    other_ways();
#ifdef S3_WIFI
    searches();
#else
    ERROR(OS_OFFLINE, "scan", "");
#endif
    foreign();
    no_room();
    subnets();
    offline();
    cancelled();
    CHECK(svc_room_recall());
    free(page);
    if (answers)
        fclose(answers);
    TEST_END();
}
