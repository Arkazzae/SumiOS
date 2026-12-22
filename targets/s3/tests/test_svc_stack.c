/* The service transport on the native stack (svc/stack.c). A second
 * stack on a virtual wire plays router, DNS server and TCP peer. A third
 * link on the device stands for the USB cable: private, so no service
 * may use it. Nothing leaves the process. */
#include "ip_wire.h"
#include "test.h"
#include "../svc/stack.h"
#include "../svc/transport.h"

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

static const uint8_t DEVICE_MAC[6] = {2, 0, 0, 0, 0, 0xa}, SERVER_MAC[6] = {2, 0, 0, 0, 0, 0xb},
                     USB_MAC[6] = {2, 0, 0, 0, 0, 0xc}, HOST_MAC[6] = {2, 0, 0, 0, 0, 0xd};
#define DEVICE 0x0a00000fu /* 10.0.0.15 */
#define SERVER 0x0a000001u /* 10.0.0.1: router, DNS server and peer */
#define MASK 0xffffff00u
#define USB 0xc0a84d01u  /* 192.168.77.1/30, private */
#define USB_HOST 0xc0a84d02u
enum { PEERS = SVC_STACK_HANDLES + 1, ECHO = 7, SILENT = 9, CLOSED_PORT = 81 };

static ip_stack_t device, server;
static wire_t wire[2], usb;
static dns_t dns;
static uint32_t now = 1000;
static bool cut; /* drop everything the device sends */
static unsigned queries, usb_tcp;

/* ---- The server side --------------------------------------------------- */

static ip_udp_t resolver;
static ip_listen_t echo_listener, silent_listener;
static ip_tcp_t peers[PEERS];
static ip_tcp_t *pool[PEERS];
static uint8_t peer_rx[PEERS][4096], peer_tx[PEERS][4096];

/* Answers svc.example.test and alias-free names with SERVER, anything else
 * with NXDOMAIN. */
static void answer(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)context;
    uint8_t m[512];
    if (d->size < 17 || d->size > 400)
        return;
    ++queries;
    memcpy(m, d->data, d->size);
    char name[DNS_NAME + 1];
    size_t end;
    REQUIRE(dns_name(m, d->size, 12, name, &end));
    size_t size = end + 4;
    bool known = !strcmp(name, "svc.example.test");
    m[2] = 0x81;
    m[3] = known ? 0x80 : 0x83;
    wire_put16(m + 6, known);
    if (known) {
        static const uint8_t record[] = {0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4};
        memcpy(m + size, record, sizeof record);
        wire_put32(m + size + sizeof record, SERVER);
        size += sizeof record + 4;
    }
    REQUIRE(ip_udp_send(&server, socket, d->source, d->source_port, m, size) == IP_OK);
}

static void serve(void)
{
    for (unsigned i = 0; i < PEERS; ++i) {
        ip_tcp_t *c = &peers[i];
        if (c->local_port != ECHO)
            continue;
        uint8_t b[512];
        size_t n = ip_tcp_read(c, b, sizeof b);
        if (n)
            REQUIRE(ip_tcp_write(c, b, n) == n);
        /* Answer FIN with FIN. */
        if (ip_tcp_state(c) == IP_TCP_CLOSE_WAIT && !c->rx_used)
            ip_tcp_shutdown(c);
        if (ip_tcp_state(c) == IP_TCP_CLOSED)
            ip_tcp_release(c);
    }
}

/* ---- The wire ------------------------------------------------------------ */

static void carry(wire_t *from, wire_t *to, bool drop)
{
    uint8_t f[1600];
    for (unsigned n; (n = wire_take(from, f));)
        if (!drop)
            wire_put(to, f, n);
}

static void turn(void)
{
    now += 5;
    ip_input(&device, now);
    svc_stack_step(now);
    ip_output(&device, now);
    carry(&wire[0], &wire[1], cut);
    ip_input(&server, now);
    serve();
    ip_output(&server, now);
    carry(&wire[1], &wire[0], false);
    uint8_t f[1600];
    for (unsigned n; (n = wire_take(&usb, f));)
        usb_tcp += n > 34 && f[12] == 8 && f[13] == 0 && f[23] == 6;
}

static int wait_status(int h, int want, unsigned turns)
{
    int s = svc_tcp_status(h);
    for (unsigned i = 0; i < turns && s >= 0 && !(s & want); ++i) {
        turn();
        s = svc_tcp_status(h);
    }
    return s;
}

static void settle(unsigned turns)
{
    for (unsigned i = 0; i < turns; ++i)
        turn();
}

static void start(void)
{
    uint8_t seed[32] = {1};
    ip_init(&device, seed, now);
    seed[0] = 2;
    ip_init(&server, seed, now);
    wire_init(&wire[0], DEVICE_MAC);
    wire_init(&wire[1], SERVER_MAC);
    wire_init(&usb, USB_MAC);
    usb.link.private = true;
    REQUIRE(ip_attach(&device, &wire[0].link) && ip_attach(&device, &usb.link));
    REQUIRE(ip_attach(&server, &wire[1].link));
    ip_configure(&device, &wire[0].link, DEVICE, MASK, SERVER);
    ip_configure(&device, &usb.link, USB, 0xfffffffcu, 0);
    ip_configure(&server, &wire[1].link, SERVER, MASK, 0);
    REQUIRE(ip_arp_add(&device, &wire[0].link, SERVER, SERVER_MAC));
    REQUIRE(ip_arp_add(&device, &usb.link, USB_HOST, HOST_MAC));
    REQUIRE(ip_arp_add(&server, &wire[1].link, DEVICE, DEVICE_MAC));
    dns_init(&dns, &device);
    dns_servers(&dns, SERVER, 0);
    REQUIRE(ip_udp_open(&server, &resolver, NULL, 53, answer, NULL) == IP_OK);
    for (unsigned i = 0; i < PEERS; ++i) {
        ip_tcp_init(&peers[i], peer_rx[i], sizeof peer_rx[i], peer_tx[i], sizeof peer_tx[i]);
        pool[i] = &peers[i];
    }
    REQUIRE(ip_tcp_listen(&server, &echo_listener, NULL, ECHO, pool, PEERS) == IP_OK);
    REQUIRE(ip_tcp_listen(&server, &silent_listener, NULL, SILENT, pool, PEERS) == IP_OK);
}

static ip_tcp_t *peer_on(uint16_t port)
{
    for (unsigned i = 0; i < PEERS; ++i)
        if (peers[i].local_port == port && ip_tcp_state(&peers[i]) >= IP_TCP_ESTABLISHED)
            return &peers[i];
    return NULL;
}

/* ---- Tests ----------------------------------------------------------------- */

static void offline(void)
{
    svc_stack_bind(NULL, NULL, NULL);
    CHECK(!svc_stack_online());
    CHECK_EQ(svc_tcp_open("10.0.0.1", ECHO), SVC_TCP_REFUSED);
    /* The cable is private and has no default route. */
    svc_stack_bind(&device, &dns, &usb.link);
    CHECK(!svc_stack_online());
    CHECK_EQ(svc_tcp_open("192.168.77.2", ECHO), SVC_TCP_REFUSED);
    /* A link without a default route carries nothing. */
    svc_stack_bind(&device, &dns, &wire[0].link);
    ip_configure(&device, &wire[0].link, DEVICE, MASK, 0);
    CHECK(!svc_stack_online());
    CHECK_EQ(svc_tcp_open("10.0.0.1", ECHO), SVC_TCP_REFUSED);
    ip_configure(&device, &wire[0].link, DEVICE, MASK, SERVER);
    CHECK(svc_stack_online());
    wire[0].link.up = false;
    CHECK(!svc_stack_online());
    wire[0].link.up = true;
    CHECK_EQ(svc_tcp_status(-1), SVC_TCP_FAILED);
    CHECK_EQ(svc_tcp_status(SVC_STACK_HANDLES), SVC_TCP_FAILED);
    CHECK_EQ(svc_tcp_send(0, "x", 1), SVC_TCP_FAILED);
    CHECK_EQ(svc_tcp_recv(0, (char[1]){0}, 1), SVC_TCP_FAILED);
    svc_tcp_close(0);
    svc_tcp_close(-1);
    CHECK_EQ(svc_stack_busy(), 0);
}

/* Even a dotted address on the cable's subnet must not use the cable. */
static void cable(void)
{
    unsigned before = usb_tcp;
    int h = svc_tcp_open("192.168.77.2", ECHO);
    REQUIRE(h >= 0);
    CHECK_EQ(svc_tcp_status(h), SVC_TCP_REFUSED);
    settle(20);
    CHECK_EQ(usb_tcp, before);
    svc_tcp_close(h);
    CHECK_EQ(svc_stack_busy(), 0);
}

static void exchange(const char *host, bool lookup)
{
    unsigned asked = queries;
    int h = svc_tcp_open(host, ECHO);
    REQUIRE(h >= 0);
    CHECK_EQ(svc_tcp_status(h), 0); /* nothing happens before a step */
    int s = wait_status(h, SVC_TCP_WRITABLE, 200);
    CHECK_EQ(s, SVC_TCP_CONNECTED | SVC_TCP_WRITABLE);
    CHECK_EQ(queries - asked, lookup);
    char out[3000], in[3000];
    for (size_t i = 0; i < sizeof out; ++i)
        out[i] = (char)(i * 7 + 1);
    size_t sent = 0, got = 0;
    for (unsigned i = 0; i < 2000 && got < sizeof in; ++i) {
        int n = svc_tcp_send(h, out + sent, sizeof out - sent);
        REQUIRE(n >= 0);
        sent += (size_t)n;
        /* The send buffer is smaller than the message. */
        CHECK(sent < sizeof out || i > 0);
        turn();
        n = svc_tcp_recv(h, in + got, sizeof in - got);
        REQUIRE(n >= 0);
        got += (size_t)n;
    }
    CHECK_EQ(got, sizeof in);
    CHECK(!memcmp(in, out, sizeof in));
    CHECK_EQ(svc_tcp_recv(h, in, sizeof in), 0);
    CHECK_EQ(svc_stack_busy(), 1);
    /* The close finishes in the background, FIN both ways. */
    svc_tcp_close(h);
    CHECK_EQ(svc_tcp_status(h), SVC_TCP_FAILED);
    CHECK_EQ(svc_stack_busy(), 1);
    settle(200);
    CHECK_EQ(svc_stack_busy(), 0);
}

/* The peer closes first: the rest of the data, then the end. */
static void peer_end(void)
{
    int h = svc_tcp_open("10.0.0.1", SILENT);
    REQUIRE(h >= 0);
    REQUIRE(wait_status(h, SVC_TCP_CONNECTED, 200) == (SVC_TCP_CONNECTED | SVC_TCP_WRITABLE));
    ip_tcp_t *p = peer_on(SILENT);
    REQUIRE(p);
    REQUIRE(ip_tcp_write(p, "bye", 3) == 3);
    ip_tcp_shutdown(p);
    CHECK(wait_status(h, SVC_TCP_READABLE, 200) & SVC_TCP_READABLE);
    settle(5);
    char b[8];
    CHECK_EQ(svc_tcp_recv(h, b, sizeof b), 3);
    CHECK(!memcmp(b, "bye", 3));
    CHECK_EQ(svc_tcp_recv(h, b, sizeof b), SVC_TCP_END);
    CHECK_EQ(svc_tcp_status(h), SVC_TCP_CONNECTED | SVC_TCP_READABLE | SVC_TCP_WRITABLE);
    svc_tcp_close(h);
    settle(200);
    CHECK_EQ(ip_tcp_state(p), IP_TCP_CLOSED);
    ip_tcp_release(p);
    CHECK_EQ(svc_stack_busy(), 0);
}

static void failures(void)
{
    /* No listener: the server answers the SYN with RST. */
    int h = svc_tcp_open("10.0.0.1", CLOSED_PORT);
    REQUIRE(h >= 0);
    CHECK_EQ(wait_status(h, SVC_TCP_CONNECTED, 200), SVC_TCP_REFUSED);
    CHECK_EQ(svc_tcp_send(h, "x", 1), SVC_TCP_REFUSED);
    svc_tcp_close(h);
    CHECK_EQ(svc_stack_busy(), 0);

    /* A name the server does not know. */
    unsigned asked = queries;
    h = svc_tcp_open("gone.example.test", ECHO);
    REQUIRE(h >= 0);
    CHECK_EQ(wait_status(h, SVC_TCP_CONNECTED, 200), SVC_TCP_NO_NAME);
    CHECK_EQ(queries - asked, 1);
    svc_tcp_close(h);
    CHECK_EQ(svc_tcp_open("not a name", ECHO) >= 0, true);
    CHECK_EQ(svc_tcp_status(0), SVC_TCP_NO_NAME);
    svc_tcp_close(0);

    /* Closed while the lookup runs: the query stops, the slot is free. */
    dns_flush(&dns);
    h = svc_tcp_open("svc.example.test", ECHO);
    REQUIRE(h >= 0);
    CHECK_EQ(svc_tcp_status(h), 0);
    svc_tcp_close(h);
    CHECK_EQ(svc_stack_busy(), 0);
    settle(20);

    /* A reset after the handshake. */
    h = svc_tcp_open("10.0.0.1", SILENT);
    REQUIRE(h >= 0);
    REQUIRE(wait_status(h, SVC_TCP_CONNECTED, 200) > 0);
    ip_tcp_t *p = peer_on(SILENT);
    REQUIRE(p);
    ip_tcp_abort(&server, p);
    ip_tcp_release(p);
    CHECK_EQ(wait_status(h, 0x100, 200), SVC_TCP_RESET);
    CHECK_EQ(svc_tcp_recv(h, (char[4]){0}, 4), SVC_TCP_RESET);
    svc_tcp_close(h);
    CHECK_EQ(svc_stack_busy(), 0);

    /* The link loses its address under an open connection. */
    h = svc_tcp_open("10.0.0.1", SILENT);
    REQUIRE(wait_status(h, SVC_TCP_CONNECTED, 200) > 0);
    ip_configure(&device, &wire[0].link, 0, 0, 0);
    CHECK_EQ(svc_tcp_status(h), SVC_TCP_FAILED);
    CHECK_EQ(svc_tcp_open("10.0.0.1", SILENT), SVC_TCP_REFUSED);
    svc_tcp_close(h);
    ip_configure(&device, &wire[0].link, DEVICE, MASK, SERVER);
    REQUIRE(ip_arp_add(&device, &wire[0].link, SERVER, SERVER_MAC));
    settle(400);
    for (unsigned i = 0; i < PEERS; ++i)
        if (peers[i].local_port == SILENT) {
            ip_tcp_abort(&server, &peers[i]);
            ip_tcp_release(&peers[i]);
        }
    CHECK_EQ(svc_stack_busy(), 0);
}

/* A peer that never answers the FIN is cut off after the linger time. */
static void linger(void)
{
    int h = svc_tcp_open("10.0.0.1", SILENT);
    REQUIRE(wait_status(h, SVC_TCP_CONNECTED, 200) > 0);
    cut = true;
    svc_tcp_close(h);
    uint32_t closed = now;
    while (svc_stack_busy() && now - closed < 2 * SVC_STACK_LINGER)
        turn();
    CHECK_EQ(svc_stack_busy(), 0);
    CHECK(now - closed >= SVC_STACK_LINGER);
    CHECK(now - closed < SVC_STACK_LINGER + 100);
    cut = false;
    for (unsigned i = 0; i < PEERS; ++i)
        if (peers[i].local_port == SILENT) {
            ip_tcp_abort(&server, &peers[i]);
            ip_tcp_release(&peers[i]);
        }
    settle(20);
}

/* After the close the peer sends `tail` bytes, or without end for 0, and
 * then its FIN. While `held`, nothing of ours reaches it. True when it was
 * reset. All it sent after the close is in *sent. */
static bool talkative(size_t tail, bool held, size_t *sent)
{
    static const uint8_t noise[1024], last[100] = {7};
    int h = svc_tcp_open("10.0.0.1", SILENT);
    REQUIRE(wait_status(h, SVC_TCP_CONNECTED, 200) > 0);
    settle(5);
    ip_tcp_t *c = peer_on(SILENT);
    REQUIRE(c);
    REQUIRE(ip_tcp_write(c, noise, sizeof noise) == sizeof noise);
    settle(5);
    /* What the caller left unread counts for nothing. */
    cut = held;
    CHECK_EQ(svc_tcp_send(h, last, sizeof last), (int)sizeof last);
    svc_tcp_close(h);
    uint32_t closed = now;
    size_t got = 0;
    *sent = 0;
    bool reset = false;
    while (!reset && (svc_stack_busy() || ip_tcp_state(c) >= IP_TCP_ESTABLISHED) &&
           now - closed < 2 * SVC_STACK_LINGER) {
        if (held && now - closed > 500) {
            CHECK_EQ(svc_stack_busy(), 1); /* It has not got all of ours. */
            cut = held = false;
        }
        size_t n = tail && tail - *sent < sizeof noise ? tail - *sent : sizeof noise;
        if (ip_tcp_state(c) >= IP_TCP_ESTABLISHED && n)
            *sent += ip_tcp_write(c, noise, n);
        if (tail && *sent == tail && ip_tcp_state(c) == IP_TCP_CLOSE_WAIT)
            ip_tcp_shutdown(c);
        turn();
        uint8_t b[sizeof last];
        got += ip_tcp_read(c, b, sizeof b);
        reset = ip_tcp_state(c) == IP_TCP_CLOSED && ip_tcp_error(c) == IP_ERESET;
    }
    CHECK_EQ(got, sizeof last);
    CHECK_EQ(svc_stack_busy(), 0);
    CHECK(now - closed < 1500); /* Long before the linger time. */
    if (ip_tcp_state(c) != IP_TCP_CLOSED)
        ip_tcp_abort(&server, c);
    ip_tcp_release(c);
    settle(20);
    return reset;
}

static void tails(void)
{
    size_t sent;
    CHECK(talkative(0, false, &sent));
    CHECK(sent > SVC_STACK_TAIL && sent < 4 * SVC_STACK_TAIL);
    CHECK(talkative(0, true, &sent));
    CHECK(!talkative(600, false, &sent));
    CHECK_EQ(sent, 600);
    CHECK(!talkative(SVC_STACK_TAIL, false, &sent));
}

/* A SYN that is never answered ends at the connect deadline. */
static void unanswered(void)
{
    cut = true;
    int h = svc_tcp_open("10.0.0.1", ECHO);
    REQUIRE(h >= 0);
    uint32_t opened = now;
    int s = wait_status(h, SVC_TCP_CONNECTED, 2 * SVC_STACK_CONNECT / 5);
    CHECK_EQ(s, SVC_TCP_FAILED);
    CHECK(now - opened >= SVC_STACK_CONNECT);
    svc_tcp_close(h);
    cut = false;
    CHECK_EQ(svc_stack_busy(), 0);
}

/* The test is built with S3_IDLE_TEST: the buffers of a FREE handle hold
 * 0xA5 and may not be touched. A drop resets what is open or still
 * closing and forgets a lookup or a failure, all at once. */
static void drop(void)
{
    svc_stack_drop();
    CHECK_EQ(svc_stack_busy(), 0);
    int open = svc_tcp_open("10.0.0.1", SILENT), closing = svc_tcp_open("10.0.0.1", SILENT);
    REQUIRE(wait_status(open, SVC_TCP_CONNECTED, 200) > 0);
    REQUIRE(wait_status(closing, SVC_TCP_CONNECTED, 200) > 0);
    settle(5);
    CHECK_EQ(svc_tcp_send(open, "left", 4), 4);
    svc_tcp_close(closing);
    settle(5);
    CHECK_EQ(svc_stack_busy(), 2);
    svc_stack_drop();
    CHECK_EQ(svc_stack_busy(), 0);
    CHECK_EQ(svc_tcp_status(open), SVC_TCP_FAILED);
    settle(20);
    unsigned resets = 0;
    for (unsigned i = 0; i < PEERS; ++i)
        if (peers[i].local_port == SILENT) {
            resets += ip_tcp_state(&peers[i]) == IP_TCP_CLOSED && ip_tcp_error(&peers[i]) == IP_ERESET;
            ip_tcp_abort(&server, &peers[i]);
            ip_tcp_release(&peers[i]);
        }
    REQUIRE(resets == 2);

    dns_flush(&dns);
    int lookup = svc_tcp_open("svc.example.test", ECHO), failed = svc_tcp_open("not a name", ECHO);
    REQUIRE(lookup >= 0 && failed >= 0);
    CHECK_EQ(svc_tcp_status(lookup), 0);
    CHECK_EQ(svc_tcp_status(failed), SVC_TCP_NO_NAME);
    svc_stack_drop();
    CHECK_EQ(svc_stack_busy(), 0);
    CHECK_EQ(svc_tcp_status(lookup), SVC_TCP_FAILED);
    CHECK_EQ(svc_tcp_status(failed), SVC_TCP_FAILED);
    settle(50);
    CHECK_EQ(svc_stack_busy(), 0);
    /* The handles serve again, and the dropped lookup left nothing: the
     * name is asked for once more. */
    exchange("svc.example.test", true);
}

static void full(void)
{
    int h[SVC_STACK_HANDLES];
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i) {
        h[i] = svc_tcp_open("10.0.0.1", ECHO);
        CHECK(h[i] >= 0);
    }
    CHECK_EQ(svc_tcp_open("10.0.0.1", ECHO), SVC_TCP_NO_ROOM);
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i)
        CHECK(wait_status(h[i], SVC_TCP_CONNECTED, 200) > 0);
    /* A new connection takes over a handle that is still closing. */
    svc_tcp_close(h[0]);
    CHECK_EQ(svc_stack_busy(), SVC_STACK_HANDLES);
    int again = svc_tcp_open("10.0.0.1", ECHO);
    CHECK_EQ(again, h[0]);
    CHECK(wait_status(again, SVC_TCP_CONNECTED, 200) > 0);
    CHECK(wait_status(h[1], SVC_TCP_CONNECTED, 1) > 0);
    /* Unbinding aborts everything at once. */
    svc_stack_bind(NULL, NULL, NULL);
    CHECK_EQ(svc_stack_busy(), 0);
    CHECK_EQ(svc_tcp_status(again), SVC_TCP_FAILED);
    settle(50);
    svc_stack_bind(&device, &dns, &wire[0].link);
}

/* Once the cable and a service link share this stack, the Portal's
 * eight clients and every service handle are open at once within
 * IP_TCP_MAX. A service beyond its handles is told no room. Here the
 * server stands in for the Portal's browser on a device listener. */
static void portal(void)
{
    enum { CLIENTS = SVC_STACK_PORTAL, WEB = 80 };
    static ip_tcp_t accepted[CLIENTS], browser[CLIENTS];
    static uint8_t buffers[4][CLIENTS][1024];
    static ip_tcp_t *slots[CLIENTS];
    static ip_listen_t web;
    for (unsigned i = 0; i < CLIENTS; ++i) {
        ip_tcp_init(&accepted[i], buffers[0][i], 1024, buffers[1][i], 1024);
        ip_tcp_init(&browser[i], buffers[2][i], 1024, buffers[3][i], 1024);
        slots[i] = &accepted[i];
    }
    REQUIRE(ip_tcp_listen(&device, &web, NULL, WEB, slots, CLIENTS) == IP_OK);
    for (unsigned i = 0; i < CLIENTS; ++i)
        REQUIRE(ip_tcp_connect(&server, &browser[i], DEVICE, WEB) == IP_OK);
    settle(20);
    for (unsigned i = 0; i < CLIENTS; ++i)
        CHECK_EQ(ip_tcp_state(&accepted[i]), IP_TCP_ESTABLISHED);
    int h[SVC_STACK_HANDLES];
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i) {
        h[i] = svc_tcp_open("10.0.0.1", ECHO);
        CHECK(h[i] >= 0);
    }
    CHECK_EQ(svc_tcp_open("10.0.0.1", ECHO), SVC_TCP_NO_ROOM);
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i) {
        CHECK(wait_status(h[i], SVC_TCP_CONNECTED, 200) > 0);
        CHECK_EQ(svc_tcp_send(h[i], "p", 1), 1);
        CHECK(wait_status(h[i], SVC_TCP_READABLE, 200) & SVC_TCP_READABLE);
        char b = 0;
        CHECK_EQ(svc_tcp_recv(h[i], &b, 1), 1);
        CHECK_EQ(b, 'p');
    }
    /* The Portal's side still carries data both ways. */
    for (unsigned i = 0; i < CLIENTS; ++i) {
        CHECK_EQ(ip_tcp_state(&accepted[i]), IP_TCP_ESTABLISHED);
        CHECK_EQ(ip_tcp_write(&browser[i], "GET", 3), 3);
    }
    settle(20);
    for (unsigned i = 0; i < CLIENTS; ++i) {
        char b[4] = {0};
        CHECK_EQ(ip_tcp_read(&accepted[i], b, sizeof b), 3);
        CHECK_EQ(ip_tcp_write(&accepted[i], "OK", 2), 2);
    }
    settle(20);
    for (unsigned i = 0; i < CLIENTS; ++i) {
        char b[4] = {0};
        CHECK_EQ(ip_tcp_read(&browser[i], b, sizeof b), 2);
    }
    for (unsigned i = 0; i < SVC_STACK_HANDLES; ++i)
        svc_tcp_close(h[i]);
    for (unsigned i = 0; i < CLIENTS; ++i) {
        ip_tcp_abort(&device, &accepted[i]);
        ip_tcp_release(&accepted[i]);
        ip_tcp_abort(&server, &browser[i]);
        ip_tcp_release(&browser[i]);
    }
    settle(200);
    CHECK_EQ(svc_stack_busy(), 0);
}

/* Connect, close, connect, close, connect with no turn in between for
 * the FIN exchanges: a redirect chain or consecutive downloads. Each new
 * connection takes over the oldest closing handle. */
static void hops(void)
{
    for (unsigned i = 0; i < 5; ++i) {
        int h = svc_tcp_open("10.0.0.1", ECHO);
        CHECK(h >= 0);
        CHECK(wait_status(h, SVC_TCP_CONNECTED, 200) > 0);
        CHECK_EQ(svc_tcp_send(h, "h", 1), 1);
        CHECK(wait_status(h, SVC_TCP_READABLE, 200) & SVC_TCP_READABLE);
        char b = 0;
        CHECK_EQ(svc_tcp_recv(h, &b, 1), 1);
        svc_tcp_close(h);
    }
    settle(200);
    CHECK_EQ(svc_stack_busy(), 0);
}

int main(void)
{
    start();
    offline();
    cable();
    exchange("10.0.0.1", false);
    exchange("svc.example.test", true);
    exchange("SVC.Example.Test.", false); /* from the cache */
    peer_end();
    failures();
    linger();
    tails();
    unanswered();
    portal();
    hops();
    drop();
    full();
    printf("svc stack: %u DNS queries, %u handles of %u bytes\n", queries, SVC_STACK_HANDLES,
           (unsigned)(SVC_STACK_RX + SVC_STACK_TX));
    TEST_END();
}
