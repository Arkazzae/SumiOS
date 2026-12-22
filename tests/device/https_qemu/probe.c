/* QEMU only. The native TLS server behind the IPv4 stack, reached from
 * the test runner through slirp's hostfwd on 127.0.0.1. The runner passes
 * restrict=on, so nothing leaves the machine. The page handler stands in
 * for the Portal's HTTP layer: it gets request bytes like http_input and
 * gives answer bytes like http_output, and tls/https.c does the rest.
 *
 * The identity was made by tools/portal/portal-tls.sh for this build and
 * is loaded from its PEM text as the release keeps it. The seed is fixed,
 * which is fine for a test image and nowhere else. */
#include "ip/ip.h"
#include "ip/dhcp.h"
#include "ip/opencores.h"
#include "tls/https.h"
#include "scheduler.h"
#include "clock.h"
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "identity.h"
#include <string.h>

#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
enum { PORT = 443, CLIENTS = 2, WINDOW = 2048, PAGE = 3000, WAIT = 60000 };

/* One answer: a header and PAGE bytes, the first line naming the suite,
 * the group and whether a HelloRetryRequest was needed. */
typedef struct {
    https_t *https;
    char request[512], head[200];
    unsigned used, head_size, total, sent;
    uint32_t started;
    bool ready, told;
} page_t;

static struct {
    oeth_t eth;
    ip_stack_t ip;
    dhcp_t dhcp;
    ip_listen_t web;
    ip_tcp_t *pool[CLIENTS];
    struct {
        ip_tcp_t tcp;
        uint8_t rx[WINDOW], tx[WINDOW];
        https_t https;
        page_t page;
        bool open;
    } c[CLIENTS];
    tls_identity_t id;
    s3_clock_t clock;
    unsigned per_ms, pages, opened;
} g;

static uint32_t now(void)
{
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    return s3_clock_update(&g.clock, v, g.per_ms);
}

static void net(void)
{
    uint32_t t = now();
    ip_input(&g.ip, t);
    dhcp_step(&g.dhcp, t);
    ip_output(&g.ip, t);
}

static unsigned decimal(char *out, uint32_t v)
{
    char d[12];
    unsigned k = 0, n = 0;
    do {
        d[k++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (k)
        out[n++] = d[--k];
    return n;
}

static unsigned hex(char *out, unsigned v, unsigned digits)
{
    static const char x[] = "0123456789abcdef";
    for (unsigned i = 0; i < digits; ++i)
        out[i] = x[(v >> (4 * (digits - 1 - i))) & 15];
    return digits;
}

static unsigned text(char *out, const char *s)
{
    unsigned n = (unsigned)strlen(s);
    memcpy(out, s, n);
    return n;
}

static void say(const char *marker, uint32_t a, uint32_t b)
{
    char line[96];
    unsigned n = text(line, marker);
    line[n++] = ' ';
    n += decimal(line + n, a);
    line[n++] = ' ';
    n += decimal(line + n, b);
    line[n++] = '\n';
    line[n] = 0;
    emit(line);
}

static void page_random(void *context, uint8_t *out, size_t size)
{
    (void)context;
    ip_random(&g.ip, out, size);
}

static void page_reset(void *context)
{
    page_t *p = context;
    https_t *h = p->https;
    memset(p, 0, sizeof *p);
    p->https = h;
    p->started = now();
}

static bool page_input(void *context, const uint8_t *data, size_t size)
{
    page_t *p = context;
    if (p->ready || size > sizeof p->request - p->used)
        return false;
    memcpy(p->request + p->used, data, size);
    p->used += (unsigned)size;
    for (unsigned i = 0; i + 4 <= p->used && !p->ready; ++i)
        p->ready = !memcmp(p->request + i, "\r\n\r\n", 4);
    if (p->ready) {
        const tls_server_t *s = &p->https->tls;
        char *h = p->head;
        unsigned n = text(h, "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nConnection: close\r\nContent-Length: ");
        n += decimal(h + n, PAGE);
        n += text(h + n, "\r\n\r\n");
        p->total = n + PAGE;
        n += text(h + n, "sumi-https suite=");
        n += hex(h + n, s->suite, 4);
        n += text(h + n, " group=");
        n += decimal(h + n, s->group);
        n += text(h + n, " hellos=");
        n += decimal(h + n, s->hellos);
        n += text(h + n, s->alpn ? " alpn=http/1.1\n" : " alpn=none\n");
        p->head_size = n;
    }
    return true;
}

/* The header with the first line of the body, then 'x' up to PAGE bytes
 * of body, the last one a newline. */
static int page_output(void *context, uint8_t *out, unsigned room)
{
    page_t *p = context;
    unsigned n = 0;
    while (p->ready && n < room && p->sent < p->total) {
        out[n++] = p->sent < p->head_size ? (uint8_t)p->head[p->sent] : p->sent + 1 == p->total ? '\n' : 'x';
        ++p->sent;
    }
    return (int)n;
}

static bool page_finished(void *context)
{
    page_t *p = context;
    bool done = p->ready && p->sent == p->total;
    if (done && !p->told) {
        p->told = true;
        say("@https-page", ++g.pages, now() - p->started);
    }
    return done;
}

static const https_handler_t handler = {
    .random = page_random,
    .input = page_input,
    .output = page_output,
    .finished = page_finished,
    .reset = page_reset,
};

static bool lease(void)
{
    if (!oeth_open(&g.eth)) {
        emit("!open-eth\n");
        return false;
    }
    g.eth.link.up = true;
    ip_attach(&g.ip, &g.eth.link);
    if (dhcp_start(&g.dhcp, &g.ip, &g.eth.link, now()) != IP_OK) {
        emit("!dhcp-start\n");
        return false;
    }
    for (uint32_t start = now(); g.dhcp.state != DHCP_BOUND;) {
        net();
        if (now() - start > WAIT) {
            emit("!dhcp-timeout\n");
            return false;
        }
    }
    emit("@ip-lease\n");
    return true;
}

void probe(void)
{
    s3_confirm_boot();
    unsigned mhz = s3_clock_mhz(REG(0x600c0060), REG(0x600c0010));
    if (!mhz) {
        emit("!clock\n");
        return;
    }
    g.per_ms = mhz * 1000;
    uint32_t v;
    __asm__ volatile ("rsr.ccount %0" : "=a"(v) :: "memory");
    g.clock.boundary = v;
    static const uint8_t seed[32] = "SumiOS QEMU HTTPS test seed";
    ip_init(&g.ip, seed, now());
    if (!lease())
        return;
    uint32_t started = now();
    int r = tls_identity_pem(&g.id, portal_crt, sizeof portal_crt, portal_key, sizeof portal_key);
    if (r != TLS_IDENTITY_OK) {
        say("!identity", (uint32_t)-r, 0);
        return;
    }
    uint32_t loaded = now() - started;
    for (unsigned i = 0; i < CLIENTS; ++i) {
        ip_tcp_init(&g.c[i].tcp, g.c[i].rx, sizeof g.c[i].rx, g.c[i].tx, sizeof g.c[i].tx);
        g.c[i].page.https = &g.c[i].https;
        g.pool[i] = &g.c[i].tcp;
    }
    if (ip_tcp_listen(&g.ip, &g.web, &g.eth.link, PORT, g.pool, CLIENTS) != IP_OK) {
        emit("!listen\n");
        return;
    }
    say("@https-ready", loaded, (uint32_t)sizeof(tls_server_t));
    unsigned idle = 0;
    for (;;) {
        net();
        unsigned free = 0;
        for (unsigned i = 0; i < CLIENTS; ++i) {
            https_step(&g.c[i].https, &g.ip, &g.c[i].tcp, &g.id, &handler, &g.c[i].page);
            /* Every new connection by its number. One may come in the same turn
             * in which the last one ends, so counting those in use misses it. */
            bool open = ip_tcp_state(&g.c[i].tcp) != IP_TCP_FREE;
            if (open && !g.c[i].open)
                say("@https-open", ++g.opened, i);
            g.c[i].open = open;
            free += !open;
        }
        /* A connection that is still closing takes no SYN, so the runner
         * waits for this before it opens every slot at once. */
        if (free == CLIENTS && idle != g.pages) {
            idle = g.pages;
            say("@https-idle", idle, 0);
        }
    }
}
