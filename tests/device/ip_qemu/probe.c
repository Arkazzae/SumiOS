/* QEMU only. The native IPv4 stack against an independent peer: QEMU's
 * user-mode network (slirp) on an OpenCores Ethernet MAC. DHCP comes
 * from slirp, TCP goes through guestfwd to servers the runner starts on
 * 127.0.0.1. The runner passes restrict=on, which blocks TCP to the host
 * and the Internet, and slirp then leaves the router and DNS options out
 * of its leases. DNS and SNTP are not tested here: slirp's DNS forwarder
 * could ask the host's real resolvers, and NTP would need the Internet.
 * Host tests cover both against fake servers.
 *
 * The seed is fixed. That is fine for a test image and nowhere else. */
#include "ip/ip.h"
#include "ip/dhcp.h"
#include "ip/opencores.h"
#include "tls/client.h"
#include "scheduler.h"
#include "clock.h"
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "boot/loader/sha256.h"
#include "chain.h"
#include <string.h>

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define SERVER (10u << 24 | 2u << 8 | 100u) /* 10.0.2.100, forwarded by the runner */
#define HOST (10u << 24 | 2u << 8 | 2u)      /* slirp's alias for the host */
enum { BULK = 5000, SECURE = 5001, STREAM = 256 * 1024, WAIT = 60000 };

static struct {
    oeth_t eth;
    ip_stack_t ip;
    dhcp_t dhcp;
    ip_tcp_t tcp;
    uint8_t rx[8192], tx[8192];
    tls_client_t tls;
    s3_clock_t clock;
    unsigned per_ms;
} g;

static uint32_t now(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return s3_clock_update(&g.clock, v, g.per_ms);
}

static void poll(void)
{
    uint32_t t = now();
    ip_input(&g.ip, t);
    dhcp_step(&g.dhcp, t);
    ip_output(&g.ip, t);
}

static void say(const char *marker, const uint8_t *bytes, unsigned size, uint32_t number)
{
    static const char digits[] = "0123456789abcdef";
    char line[128];
    unsigned n = 0;
    while (*marker)
        line[n++] = *marker++;
    if (bytes) {
        line[n++] = ' ';
        for (unsigned i = 0; i < size; ++i) {
            line[n++] = digits[bytes[i] >> 4];
            line[n++] = digits[bytes[i] & 15];
        }
    }
    if (number != UINT32_MAX) {
        char d[12];
        unsigned k = 0;
        do {
            d[k++] = '0' + number % 10;
            number /= 10;
        } while (number);
        line[n++] = ' ';
        while (k)
            line[n++] = d[--k];
    }
    line[n++] = '\n';
    line[n] = 0;
    emit(line);
}

static bool fail(const char *why)
{
    emit(why);
    return false;
}

static bool lease(void)
{
    if (!oeth_open(&g.eth))
        return fail("!open-eth\n");
    g.eth.link.up = true;
    ip_attach(&g.ip, &g.eth.link);
    if (dhcp_start(&g.dhcp, &g.ip, &g.eth.link, now()) != IP_OK)
        return fail("!dhcp-start\n");
    for (uint32_t start = now(); g.dhcp.state != DHCP_BOUND;) {
        poll();
        if (now() - start > WAIT)
            return fail("!dhcp-timeout\n");
    }
    uint8_t a[16];
    uint32_t words[4] = {g.dhcp.address, g.dhcp.mask, g.dhcp.router, g.dhcp.dns[0]};
    for (unsigned i = 0; i < 16; ++i)
        a[i] = words[i / 4] >> (24 - 8 * (i % 4));
    say("@ip-lease", a, 16, g.dhcp.lease);
    return g.eth.link.address == g.dhcp.address;
}

/* restrict=on: no TCP to the host except through guestfwd. slirp maps
 * 10.0.2.2 to the host's loopback, so this stays on the host. The lease
 * has no router and no DNS server under restrict=on, so the address is
 * fixed here. */
static bool isolated(void)
{
    ip_tcp_init(&g.tcp, g.rx, sizeof g.rx, g.tx, sizeof g.tx);
    int error = ip_tcp_connect(&g.ip, &g.tcp, HOST, 22);
    if (error != IP_OK) {
        say("!host-connect", NULL, 0, (uint32_t)-error);
        return false;
    }
    ip_tcp_deadline(&g.tcp, now() + 3000);
    while (g.tcp.state != IP_TCP_CLOSED && g.tcp.state != IP_TCP_ESTABLISHED)
        poll();
    if (g.tcp.state == IP_TCP_ESTABLISHED)
        return fail("!host-reached\n");
    say("@ip-isolated", NULL, 0, UINT32_MAX);
    return true;
}

/* Wait up to 2 s until slirp has acknowledged our FIN. */
static bool closed(void)
{
    for (uint32_t end = now() + 2000; g.tcp.state != IP_TCP_FIN_WAIT_2 &&
                                      g.tcp.state != IP_TCP_CLOSED && (int32_t)(now() - end) < 0;)
        poll();
    return g.tcp.state == IP_TCP_FIN_WAIT_2 || g.tcp.state == IP_TCP_CLOSED;
}

static bool connect(unsigned port)
{
    ip_tcp_init(&g.tcp, g.rx, sizeof g.rx, g.tx, sizeof g.tx);
    if (ip_tcp_connect(&g.ip, &g.tcp, SERVER, port) != IP_OK)
        return fail("!connect\n");
    ip_tcp_deadline(&g.tcp, now() + WAIT);
    while (g.tcp.state == IP_TCP_SYN_SENT)
        poll();
    return g.tcp.state == IP_TCP_ESTABLISHED || fail("!connect\n");
}

static uint32_t next(uint32_t *x)
{
    *x ^= *x << 13;
    *x ^= *x >> 17;
    *x ^= *x << 5;
    return *x;
}

/* Read exactly size bytes, hashing them when h is given. */
static bool take(uint8_t *out, unsigned size, s3_sha256_t *h)
{
    while (size) {
        const uint8_t *data;
        size_t n = ip_tcp_peek(&g.tcp, &data);
        if (!n) {
            if (g.tcp.state == IP_TCP_CLOSED || g.tcp.state == IP_TCP_CLOSE_WAIT)
                return fail("!tcp-short\n");
            poll();
            continue;
        }
        if (n > size)
            n = size;
        if (out) {
            memcpy(out, data, n);
            out += n;
        }
        if (h)
            s3_sha256_add(h, data, n);
        ip_tcp_consume(&g.tcp, n);
        size -= n;
    }
    return true;
}

/* Length, stream, then the host's digest of it. The host answers with
 * its own length and stream. guestfwd keeps one host connection per
 * QEMU run, so the lengths delimit the data instead of FIN. */
static bool bulk(void)
{
    if (!connect(BULK))
        return false;
    ip_tcp_deadline(&g.tcp, 0);
    uint32_t started = now(), x = 0x53554d49, word = 0;
    uint8_t length[4] = {STREAM >> 24, STREAM >> 16 & 255, STREAM >> 8 & 255, STREAM & 255};
    uint8_t digest[32], echo[32];
    s3_sha256_t h;
    s3_sha256_begin(&h);
    unsigned sent = 0;
    while (ip_tcp_write(&g.tcp, length, 4) != 4)
        poll();
    while (sent < STREAM) {
        uint8_t *space;
        size_t room = ip_tcp_space(&g.tcp, &space);
        if (room > STREAM - sent)
            room = STREAM - sent;
        for (size_t i = 0; i < room; ++i, ++sent) {
            if (!(sent & 3))
                word = next(&x);
            space[i] = word >> (8 * (sent & 3));
        }
        s3_sha256_add(&h, space, room);
        ip_tcp_commit(&g.tcp, room);
        poll();
        if (g.tcp.state == IP_TCP_CLOSED)
            return fail("!tcp-lost\n");
    }
    s3_sha256_end(&h, digest);
    if (!take(echo, 32, NULL) || memcmp(echo, digest, 32))
        return fail("!tcp-digest\n");
    say("@tcp-sent", digest, 32, now() - started);
    started = now();
    if (!take(length, 4, NULL))
        return false;
    unsigned size = (unsigned)length[0] << 24 | length[1] << 16 | length[2] << 8 | length[3];
    s3_sha256_begin(&h);
    if (size > 16 * 1024 * 1024 || !take(NULL, size, &h))
        return fail("!tcp-receive\n");
    s3_sha256_end(&h, digest);
    say("@tcp-received", digest, 32, now() - started);
    ip_tcp_close(&g.tcp);
    if (!closed())
        return fail("!tcp-fin\n");
    /* slirp holds its side open while the guestfwd chardev stays open. */
    ip_tcp_abort(&g.ip, &g.tcp);
    ip_tcp_release(&g.tcp);
    return true;
}

typedef struct {
    char text[256];
    unsigned size;
} reply_t;

static bool collect(void *context, const uint8_t *data, size_t size)
{
    reply_t *r = context;
    size_t n = size < sizeof r->text - 1 - r->size ? size : sizeof r->text - 1 - r->size;
    memcpy(r->text + r->size, data, n);
    r->size += n;
    return true;
}

/* TLS on top of ip_tcp: tls_poll and tls_write fill at most TLS_SEND
 * bytes, so ask for that much room first. tls_read takes whatever TCP
 * has received and keeps partial records itself. */
static bool secure(void)
{
    static const char request[] = "GET / HTTP/1.0\r\nHost: tls.example.test\r\n\r\n";
    if (!connect(SECURE))
        return false;
    uint32_t started = now();
    uint8_t random[64], out[TLS_SEND];
    ip_random(&g.ip, random, sizeof random);
    tls_peer_t peer = {.name = "tls.example.test", .now = CHAIN_NOW, .pins = (const uint8_t (*)[32])pin,
                       .pin_count = 1};
    if (!tls_begin(&g.tls, &peer, random))
        return fail("!tls-begin\n");
    reply_t reply = {0};
    bool asked = false;
    while (g.tls.phase != TLS_DONE) {
        poll();
        if (g.tcp.state == IP_TCP_CLOSED || g.tls.phase == TLS_FAILED)
            return fail("!tls-failed\n");
        uint8_t *space;
        if (ip_tcp_space(&g.tcp, &space) < TLS_SEND || g.tcp.tx_size - g.tcp.tx_used < TLS_SEND)
            continue;
        int n = tls_poll(&g.tls, out);
        if (n < 0)
            return fail("!tls-poll\n");
        if (n) {
            ip_tcp_write(&g.tcp, out, n);
            continue;
        }
        if (g.tls.phase == TLS_ACTIVE && !asked) {
            n = tls_write(&g.tls, (const uint8_t *)request, sizeof request - 1, out);
            if (n <= 0)
                return fail("!tls-write\n");
            ip_tcp_write(&g.tcp, out, n);
            asked = true;
            continue;
        }
        const uint8_t *data;
        size_t size = ip_tcp_peek(&g.tcp, &data);
        if (size) {
            int used = tls_read(&g.tls, data, size, collect, &reply);
            if (used < 0)
                return fail("!tls-read\n");
            ip_tcp_consume(&g.tcp, used);
        }
    }
    int n = tls_close(&g.tls, out);
    if (n <= 0)
        return fail("!tls-close\n");
    ip_tcp_write(&g.tcp, out, n);
    ip_tcp_close(&g.tcp);
    if (!closed())
        return fail("!tls-fin\n");
    static const char ok[] = "HTTP/1.0 200 ok\r\n";
    if (reply.size < sizeof ok - 1 || memcmp(reply.text, ok, sizeof ok - 1) ||
        g.tls.phase != TLS_CLOSED)
        return fail("!tls-reply\n");
    say("@tls-ok", NULL, 0, now() - started);
    ip_tcp_abort(&g.ip, &g.tcp);
    return true;
}

void probe(void)
{
    s3_confirm_boot();
    unsigned mhz = s3_clock_mhz(REG(0x600c0060), REG(0x600c0010));
    if (!mhz)
        return (void)fail("!clock\n");
    g.per_ms = mhz * 1000;
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    g.clock.boundary = v;
    static const uint8_t seed[32] = "SumiOS QEMU network test seed";
    ip_init(&g.ip, seed, now());
    if (lease() && isolated() && bulk() && secure())
        emit("@ip-done\n");
}
