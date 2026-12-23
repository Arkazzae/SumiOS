/* The tunnel around an app that takes the memory of the services
 * (svc_vpn_pause and svc_vpn_resume in svc/vpn.c, the held task pool in
 * svc/tasks.c). The VPN, the WireGuard client, the task pool, the room,
 * the network and the TCP transport are the real ones on host fibers. A
 * second IP stack on a virtual wire is the router, the resolver, the time
 * server, the WireGuard peer (wg_peer.c) and, behind the tunnel, the
 * host whose address is in AllowedIPs. Every frame the device sends is
 * checked: none may carry that address outside the tunnel. Time is
 * virtual and nothing leaves the process.
 *
 * The last case takes the arena (arena.c) from under the tunnel. */
#include "arena_block.h"
#include "idle.h"
#include "ip_wire.h"
#include "package.h"
#include "test.h"
#include "vpn/vpn.h"
#include "wg_peer.h"
#include "../app.h"
#include "../arena.h"
#include "../playback.h"
#include "../svc/net.h"
#include "../svc/room.h"
#include "../svc/stack.h"
#include "../svc/svc.h"
#include "../svc/system.h"
#include "../svc/tasks.h"
#include "../svc/transport.h"
#include "../svc/vpn.h"
#include "../wifi/system.h"
#include "freertos/task.h"
#include "radio/radio.h"

_Static_assert(SVC_TASKS == 2 && SVC_ROOM_STACKS == 1, "the test expects the board's room");

#define REQUIRE(cond)                                                  \
    do {                                                               \
        if (!(cond)) {                                                 \
            printf("%s:%d: %s (at %u ms, state %d)\n", __FILE__,       \
                   __LINE__, #cond, now, (int)state());                \
            exit(EXIT_FAILURE);                                        \
        }                                                              \
    } while (0)

static const uint8_t DEVICE_MAC[6] = {2, 0, 0, 0, 0, 0xa}, SERVER_MAC[6] = {2, 0, 0, 0, 0, 0xb};
#define DEVICE 0x0a00000fu /* 10.0.0.15 */
#define SERVER 0x0a000001u /* 10.0.0.1: router, resolver, clock and peer */
#define MASK 0xffffff00u
#define INSIDE 0x0a090001u /* 10.9.0.1, behind the tunnel */
enum { WG_PORT = 51820, ECHO = 7, PEERS = 4, EPOCH = 1800000000 };

static uint32_t now = 1000;

static vpn_state_t state(void)
{
    vpn_status_t s;
    vpn_status(&s);
    return s.state;
}

/* ---- What the VPN takes from the system ----------------------------- */

static const char *profile;
static char by_address[512], by_name[512], unknown_name[512], no_secret[512];
static int64_t utc_offset;
static bool clock_set;

int vpn_read_profile(vpn_mode_t mode, char *out, unsigned limit)
{
    (void)mode;
    if (!profile)
        return 0;
    size_t n = strlen(profile);
    if (n > limit)
        return -1;
    memcpy(out, profile, n);
    return (int)n;
}

void svc_random(void *out, size_t size)
{
    static uint32_t x = 2463534242u;
    uint8_t *p = out;
    while (size--) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        *p++ = (uint8_t)x;
    }
}

int64_t svc_utc(void)
{
    return clock_set ? utc_offset + now / 1000 : 0;
}

static void set_time(void *context, int64_t utc_us)
{
    (void)context;
    utc_offset = utc_us / 1000000 - now / 1000;
    clock_set = true;
}

/* The session holds Wi-Fi: once, while it runs, and never after it. */
static int radio;

void wifi_hold(void)
{
    ++radio;
}

void wifi_release(void)
{
    --radio;
}

/* The room's connections are not used: the request speaks plain TCP. */
void svc_conn_close(svc_conn_t *c)
{
    c->tcp = -1;
}

void tls_clear(tls_client_t *t)
{
    (void)t;
}

/* ---- The server side -------------------------------------------------- */

static wire_t wire[2];
static ip_stack_t server;
static ip_udp_t resolver, timer, vpn_port;
static ip_listen_t listener;
static ip_tcp_t peers[PEERS];
static ip_tcp_t *pool[PEERS];
static uint8_t peer_rx[PEERS][2048], peer_tx[PEERS][2048];
static peer_t peer;
static uint32_t client;
static uint16_t client_port;
/* With mute_close the echo never closes its side, so ours waits for a FIN. */
static bool mute_dns, mute_ntp, mute_peer, mute_close;
static unsigned leaks, initiations, inner_packets, requests, resets;

static void answer_dns(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)context;
    uint8_t m[512];
    if (mute_dns || d->size < 17 || d->size > 400)
        return;
    memcpy(m, d->data, d->size);
    char name[DNS_NAME + 1];
    size_t end;
    if (!dns_name(m, d->size, 12, name, &end))
        return;
    size_t size = end + 4;
    bool known = !strcmp(name, "vpn.example.test") || !strcmp(name, SVC_NTP_HOST);
    m[2] = 0x81;
    m[3] = known ? 0x80 : 0x83;
    wire_put16(m + 6, known);
    if (known) {
        static const uint8_t record[] = {0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4};
        memcpy(m + size, record, sizeof record);
        wire_put32(m + size + sizeof record, SERVER);
        size += sizeof record + 4;
    }
    ip_udp_send(&server, socket, d->source, d->source_port, m, size);
}

static void answer_time(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)context;
    if (mute_ntp || d->size < 48)
        return;
    uint8_t m[48] = {4 << 3 | 4, 2};
    memcpy(m + 24, d->data + 40, 8);
    uint32_t seconds = (uint32_t)(EPOCH + now / 1000 + 2208988800u);
    wire_put32(m + 32, seconds);
    wire_put32(m + 40, seconds);
    ip_udp_send(&server, socket, d->source, d->source_port, m, sizeof m);
}

static void answer_wg(void *context, ip_udp_t *socket, const ip_datagram_t *d);

/* The peer's end of the tunnel: a layer-3 link on the server's stack. */
static uint8_t tun_frame[1600];
static ip_link_t tun;

static uint8_t *tun_buffer(void *context)
{
    (void)context;
    return peer.session ? tun_frame : NULL;
}

static bool tun_submit(void *context, unsigned size)
{
    (void)context;
    static uint8_t message[1600];
    unsigned total = wire_be16(tun_frame + 16);
    if (mute_peer || size < 34 || total > size - 14)
        return false;
    size_t n = peer_seal(&peer, tun_frame + 14, total, message);
    return ip_udp_send(&server, &vpn_port, client, client_port, message, n) == IP_OK;
}

static unsigned tun_receive(void *context, const uint8_t **frame)
{
    (void)context;
    (void)frame;
    return 0;
}

static const ip_link_ops_t tun_ops = {tun_buffer, tun_submit, tun_receive};

static void answer_wg(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)context;
    static uint8_t out[1600], plain[1600];
    if (mute_peer || d->size < 32 || d->size > sizeof plain)
        return;
    client = d->source;
    client_port = d->source_port;
    if (d->data[0] == 1) {
        ++initiations;
        int n = peer_respond(&peer, d->data, d->size, out);
        if (n > 0)
            ip_udp_send(&server, socket, client, client_port, out, (size_t)n);
        return;
    }
    int n = peer_open(&peer, d->data, d->size, plain);
    if (n < 20)
        return;
    ++inner_packets;
    ip_deliver(&server, &tun, plain, wire_be16(plain + 2));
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
            ip_tcp_write(c, b, n);
        if (ip_tcp_state(c) == IP_TCP_CLOSE_WAIT && !c->rx_used && !mute_close)
            ip_tcp_shutdown(c);
        if (ip_tcp_state(c) == IP_TCP_CLOSED) {
            resets += ip_tcp_error(c) == IP_ERESET;
            ip_tcp_release(c);
        }
    }
}

/* A frame from the device: the address behind the tunnel may not show,
 * neither in an IPv4 header nor in an ARP question. */
static void watch(const uint8_t *f, unsigned n)
{
    unsigned type = wire_be16(f + 12);
    if (n >= 34 && type == 0x800 && (wire_be32(f + 30) & MASK) == (INSIDE & MASK))
        ++leaks;
    if (n >= 42 && type == 0x806 && (wire_be32(f + 38) & MASK) == (INSIDE & MASK))
        ++leaks;
}

static void turn(void)
{
    uint8_t f[1600];
    now += 5;
    svc_net_run(NULL, now);
    REQUIRE(radio == 0 || (radio == 1 && vpn_busy()));
    REQUIRE(radio == 1 || state() != VPN_CONNECTED);
    for (unsigned n; (n = wire_take(&wire[0], f));) {
        watch(f, n);
        wire_put(&wire[1], f, n);
    }
    ip_input(&server, now);
    serve();
    ip_output(&server, now);
    for (unsigned n; (n = wire_take(&wire[1], f));)
        if (svc_net_link())
            wire_put(&wire[0], f, n);
}

static void turns(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 5)
        turn();
}

/* ---- The device's link ------------------------------------------------- */

static void link_up(void)
{
    wire_init(&wire[0], DEVICE_MAC);
    REQUIRE(svc_net_attach(&wire[0].link, now));
    ip_stack_t *ip = svc_net_stack();
    ip_configure(ip, &wire[0].link, DEVICE, MASK, SERVER);
    REQUIRE(ip_arp_add(ip, &wire[0].link, SERVER, SERVER_MAC));
    dns_servers(svc_net_dns(), SERVER, 0);
}

static void link_down(void)
{
    svc_net_detach();
}

/* A fresh device network and a fresh server. */
static _Alignas(16) uint8_t page[32768];

static void world(bool with_link)
{
    uint8_t seed[32] = {1};
    link_down();
    profile = by_address;
    mute_dns = mute_ntp = mute_peer = mute_close = clock_set = false;
    leaks = initiations = inner_packets = requests = resets = 0;
    svc_net_start(seed, set_time, now);
    seed[0] = 2;
    ip_init(&server, seed, now);
    wire_init(&wire[1], SERVER_MAC);
    REQUIRE(ip_attach(&server, &wire[1].link));
    ip_configure(&server, &wire[1].link, SERVER, MASK, 0);
    REQUIRE(ip_arp_add(&server, &wire[1].link, DEVICE, DEVICE_MAC));
    tun = (ip_link_t){.ops = &tun_ops, .mac = {2, 0, 0, 0, 0, 0xe}, .up = true, .tunnel = true,
                      .mtu = 1420};
    REQUIRE(ip_attach(&server, &tun));
    /* A tunnel link holds its network where others hold the gateway. */
    ip_configure(&server, &tun, INSIDE, MASK, INSIDE & MASK);
    REQUIRE(ip_udp_open(&server, &resolver, NULL, 53, answer_dns, NULL) == IP_OK);
    REQUIRE(ip_udp_open(&server, &timer, NULL, 123, answer_time, NULL) == IP_OK);
    REQUIRE(ip_udp_open(&server, &vpn_port, NULL, WG_PORT, answer_wg, NULL) == IP_OK);
    memset(peers, 0, sizeof peers);
    for (unsigned i = 0; i < PEERS; ++i) {
        ip_tcp_init(&peers[i], peer_rx[i], sizeof peer_rx[i], peer_tx[i], sizeof peer_tx[i]);
        pool[i] = &peers[i];
    }
    REQUIRE(ip_tcp_listen(&server, &listener, NULL, ECHO, pool, PEERS) == IP_OK);
    peer.session = false;
    memset(peer.greatest, 0, sizeof peer.greatest);
    if (with_link)
        link_up();
}

/* ---- Tasks --------------------------------------------------------------- */

static int asked = -1; /* the request's handle */

static bool ready(void *arg)
{
    int s = svc_tcp_status(asked);
    return s < 0 || (s & *(int *)arg) != 0;
}

/* A request to the host behind the tunnel, as a service would make it. */
static void request(void *arg)
{
    (void)arg;
    asked = svc_tcp_open("10.9.0.1", ECHO);
    int want = SVC_TCP_WRITABLE;
    if (asked >= 0 && s3_fiber_park(ready, &want, 5000) && svc_tcp_send(asked, "hi", 2) == 2) {
        want = SVC_TCP_READABLE;
        char b[2];
        if (s3_fiber_park(ready, &want, 5000) && svc_tcp_recv(asked, b, 2) == 2 && !memcmp(b, "hi", 2))
            ++requests;
    }
    if (asked >= 0)
        svc_tcp_close(asked);
    vTaskDelete(NULL);
}

static void nothing(void *arg)
{
    (void)arg;
    vTaskDelete(NULL);
}

static void other(void *arg)
{
    (void)arg;
    vTaskDelete(NULL);
}

static BaseType_t create(TaskFunction_t fn, TaskHandle_t *handle)
{
    return xTaskCreatePinnedToCore(fn, "test", SVC_TASK_ASK, NULL, 1, handle, 0);
}

/* Whether another task could start now. The one made for the question is
 * ended at once. */
static bool pool_free(void)
{
    TaskHandle_t t = NULL;
    if (create(nothing, &t) != pdPASS)
        return false;
    vTaskDelete(t);
    s3_fiber_step(svc_task_fiber(t), now);
    return true;
}

static unsigned live_tasks(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < SVC_TASKS; ++i)
        n += svc_task(i)->state == S3_FIBER_READY || svc_task(i)->state == S3_FIBER_PARKED;
    return n;
}

static void run_request(void)
{
    unsigned done = requests;
    REQUIRE(create(request, NULL) == pdPASS);
    for (unsigned i = 0; i < 4000 && live_tasks(); ++i)
        turn();
    turns(300);
    REQUIRE(requests == done + 1);
}

/* ---- Steps ----------------------------------------------------------------- */

static void until(vpn_state_t want, uint32_t limit)
{
    for (uint32_t t = 0; t < limit && state() != want; t += 5)
        turn();
    REQUIRE(state() == want);
}

/* The tunnel comes back: it says STARTING, and no other task starts
 * before it says want. From then on one does. */
static void held_until(vpn_state_t want, uint32_t limit)
{
    unsigned refused = 0;
    for (uint32_t t = 0; t < limit && state() != want; t += 5) {
        REQUIRE(state() == VPN_STARTING);
        REQUIRE(create(request, NULL) == pdFAIL);
        REQUIRE(!pool_free());
        ++refused;
        turn();
    }
    REQUIRE(state() == want);
    REQUIRE(refused > 0);
    REQUIRE(pool_free());
}

static void connect(void)
{
    REQUIRE(vpn_start(VPN_WIREGUARD));
    until(VPN_CONNECTED, 60000);
    REQUIRE(pool_free());
}

/* What the arena does before it takes the memory. */
static void take(void)
{
    svc_tasks_hold(true, NULL);
    svc_vpn_pause();
    for (unsigned i = 0; i < 100 && svc_tasks_end(); ++i)
        turn();
    REQUIRE(!svc_tasks_end());
    REQUIRE(!pool_free());
}

/* Back to nothing running and nothing held. */
static void done(void)
{
    REQUIRE(vpn_disconnect());
    turns(200);
    svc_tasks_hold(false, NULL);
    REQUIRE(state() == VPN_OFF && !vpn_busy() && !live_tasks());
    turns(SVC_STACK_LINGER + 500);
    REQUIRE(!svc_stack_busy());
    svc_room_stats_t s = svc_room_stats();
    REQUIRE(!s.used && !s.leases && !s.borrowed && !s.waiting);
}

/* ---- Tests ----------------------------------------------------------------- */

/* The watcher sees a request that goes out beside the tunnel. */
static void control(void)
{
    world(true);
    until(VPN_OFF, 1000);
    REQUIRE(create(request, NULL) == pdPASS);
    turns(1000);
    REQUIRE(leaks > 0);
    for (unsigned i = 0; i < 4000 && live_tasks(); ++i)
        turn();
    REQUIRE(!requests);
    done();
}

/* No pause at all: the pool is never held, whatever the session does, and
 * a hold somebody else made is not the VPN's to end. */
static void plain(void)
{
    world(true);
    REQUIRE(vpn_start(VPN_WIREGUARD));
    REQUIRE(state() == VPN_STARTING && pool_free());
    while (state() == VPN_STARTING) {
        REQUIRE(pool_free());
        turn();
    }
    REQUIRE(state() == VPN_CONNECTED && vpn_busy() && vpn_mode() == VPN_WIREGUARD);
    vpn_status_t s;
    vpn_status(&s);
    REQUIRE(!strcmp(s.ip, "10.9.0.2") && s.peers == 1);
    run_request();
    REQUIRE(inner_packets > 0 && !leaks);
    link_down();
    until(VPN_NO_WIFI, 1000);
    REQUIRE(pool_free() && !vpn_busy());

    /* Every way a session or a start ends, under a foreign hold. */
    world(true);
    connect();
    svc_tasks_hold(true, NULL);
    link_down();
    until(VPN_NO_WIFI, 1000);
    REQUIRE(!pool_free());
    svc_tasks_hold(false, NULL);

    world(true);
    connect();
    svc_tasks_hold(true, NULL);
    REQUIRE(vpn_disconnect() && !pool_free() && !radio);
    svc_tasks_hold(false, NULL);

    world(true);
    REQUIRE(vpn_start(VPN_OPENVPN));
    svc_tasks_hold(true, NULL);
    turns(100);
    REQUIRE(!vpn_busy() && !pool_free());
    svc_tasks_hold(false, NULL);
    mute_peer = true;
    REQUIRE(vpn_start(VPN_WIREGUARD));
    turns(2000);
    svc_tasks_hold(true, NULL);
    until(VPN_TIMEOUT, 40000);
    REQUIRE(!pool_free());
    done();
}

/* A tunnel that is up: paused, the link goes and comes back, resumed. */
static void up(void)
{
    world(true);
    connect();
    run_request();
    unsigned sessions = initiations;
    take();
    REQUIRE(state() == VPN_OFF && !vpn_busy());
    link_down();
    turns(500);
    link_up();
    turns(200);
    REQUIRE(initiations == sessions);
    turns(1000); /* so that the new handshake has a later timestamp */
    svc_vpn_resume();
    REQUIRE(state() == VPN_STARTING && vpn_mode() == VPN_WIREGUARD);
    held_until(VPN_CONNECTED, 60000);
    REQUIRE(initiations > sessions && !leaks);
    unsigned inside = inner_packets;
    run_request();
    REQUIRE(inner_packets > inside && !leaks);
    done();
}

/* Paused while the start waits for the link, the clock or the resolver,
 * and in the turn it was asked for. */
static void starting(void)
{
    enum { LINK, CLOCK, RESOLVER, UNBORN };
    for (int what = LINK; what <= UNBORN; ++what) {
        world(what != LINK);
        mute_ntp = what == CLOCK;
        if (what == RESOLVER) {
            turns(500); /* the clock is set, then the resolver goes quiet */
            REQUIRE(svc_net_clock_set());
            mute_dns = true;
            profile = by_name;
        }
        REQUIRE(vpn_start(VPN_WIREGUARD));
        if (what != UNBORN)
            turns(1000);
        REQUIRE(state() == VPN_STARTING && !initiations);
        if (what == UNBORN) {
            /* No turn in between: the old start has not even run. */
            svc_tasks_hold(true, NULL);
            svc_vpn_pause();
            REQUIRE(state() == VPN_STOPPING);
        } else {
            take();
            REQUIRE(state() == VPN_OFF && !vpn_busy());
            turns(500);
        }
        svc_vpn_resume();
        REQUIRE(state() == VPN_STARTING);
        REQUIRE(!pool_free());
        for (unsigned i = 0; i < 100; ++i) {
            turn();
            REQUIRE(state() == VPN_STARTING && !pool_free());
        }
        if (what == LINK)
            link_up();
        mute_ntp = mute_dns = false;
        held_until(VPN_CONNECTED, 60000);
        REQUIRE(!leaks);
        run_request();
        done();
    }
}

/* Ways the tunnel does not come back: the pool is free with the error. */
static void errors(void)
{
    static const struct {
        const char *text;
        vpn_state_t end;
    } bad[] = {
        {NULL, VPN_NO_PROFILE},
        {"[Interface]\n", VPN_INVALID_PROFILE},
        {unknown_name, VPN_DNS_FAILED},
        {no_secret, VPN_INVALID_PROFILE}, /* found by the running session */
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
        world(true);
        connect();
        take();
        profile = bad[i].text;
        svc_vpn_resume();
        held_until(bad[i].end, 60000);
        REQUIRE(!vpn_busy() && !leaks);
        done();
    }

    /* A peer that never answers: held for the 30 s of the session. */
    world(true);
    connect();
    take();
    mute_peer = true;
    svc_vpn_resume();
    uint32_t since = now;
    held_until(VPN_TIMEOUT, 60000);
    REQUIRE(now - since >= 30000 && !vpn_busy());
    done();

    /* No service link at all, and one that goes during the handshake. */
    world(true);
    connect();
    take();
    link_down();
    svc_vpn_resume();
    since = now;
    held_until(VPN_NO_WIFI, 60000);
    REQUIRE(now - since >= 29000);
    done();

    world(true);
    connect();
    take();
    mute_peer = true;
    svc_vpn_resume();
    turns(2000);
    REQUIRE(state() == VPN_STARTING && !pool_free());
    link_down();
    held_until(VPN_NO_WIFI, 1000);
    done();

    /* The start is refused at once: the portal holds the radio, or no
     * task can be made. */
    world(true);
    connect();
    take();
    REQUIRE(vpn_portal_hold(true));
    svc_vpn_resume();
    REQUIRE(state() == VPN_PORTAL && pool_free());
    REQUIRE(vpn_portal_hold(false));
    done();

    world(true);
    connect();
    take();
    svc_tasks_hold(false, NULL);
    TaskHandle_t one, two;
    REQUIRE(create(request, &one) == pdPASS && create(request, &two) == pdPASS);
    svc_vpn_resume();
    REQUIRE(state() == VPN_NO_MEMORY && !vpn_busy());
    vTaskDelete(one);
    vTaskDelete(two);
    turns(100);
    REQUIRE(pool_free());
    done();
}

/* The remembered mode is the one that starts. */
static void mode(void)
{
    world(true);
    REQUIRE(vpn_start(VPN_OPENVPN));
    svc_tasks_hold(true, NULL);
    svc_vpn_pause();
    svc_vpn_resume();
    REQUIRE(state() == VPN_STARTING && vpn_mode() == VPN_OPENVPN && !pool_free());
    turns(100);
    REQUIRE(state() != VPN_STARTING && state() != VPN_OFF && !vpn_busy() && pool_free());
    REQUIRE(!initiations);
    done();
}

/* The user closes the tunnel while it comes back. */
static void closed(void)
{
    static const uint32_t after[] = {0, 100, 2000};
    for (unsigned i = 0; i < sizeof after / sizeof after[0]; ++i) {
        world(true);
        connect();
        take();
        mute_peer = i == 2;
        if (i == 1)
            link_down(); /* the start still waits */
        svc_vpn_resume();
        turns(after[i]);
        REQUIRE(state() == VPN_STARTING && !pool_free());
        REQUIRE(vpn_disconnect());
        REQUIRE(pool_free());
        turns(200);
        REQUIRE(state() == VPN_OFF && !vpn_busy());
        done();
    }
}

static void stays_off(void)
{
    unsigned sessions = initiations;
    svc_vpn_resume();
    REQUIRE(pool_free() && !vpn_busy() && state() == VPN_OFF);
    turns(2000);
    REQUIRE(state() == VPN_OFF && initiations == sessions);
}

/* Pause and resume in every other order. */
static void order(void)
{
    /* Nothing to remember, once and twice. */
    world(true);
    svc_tasks_hold(true, NULL);
    svc_vpn_pause();
    svc_vpn_pause();
    REQUIRE(!pool_free());
    stays_off();

    /* Twice with a tunnel: the first one counts. */
    world(true);
    connect();
    take();
    svc_vpn_pause();
    turns(1000);
    svc_vpn_resume();
    held_until(VPN_CONNECTED, 60000);
    done();

    /* The first pause remembered nothing: the second changes nothing. */
    world(true);
    svc_vpn_pause();
    connect();
    svc_vpn_pause();
    REQUIRE(state() == VPN_CONNECTED);
    svc_vpn_resume();
    REQUIRE(state() == VPN_CONNECTED && pool_free());
    done();

    /* The user had closed it before the pause, with the start's task gone
     * or still ending. */
    world(true);
    connect();
    REQUIRE(vpn_disconnect());
    take();
    stays_off();

    world(true);
    mute_ntp = true;
    REQUIRE(vpn_start(VPN_WIREGUARD));
    turns(500);
    REQUIRE(vpn_disconnect() && state() == VPN_STOPPING);
    svc_tasks_hold(true, NULL);
    svc_vpn_pause();
    turns(100);
    mute_ntp = false;
    stays_off();

    /* Closed during the pause. */
    world(true);
    connect();
    take();
    REQUIRE(vpn_disconnect() && !pool_free());
    stays_off();

    /* Started again during the pause, by a system that did not hold the
     * pool: that tunnel stands, and resume has nothing of its own to add. */
    world(true);
    connect();
    take();
    svc_tasks_hold(false, NULL);
    connect();
    unsigned sessions = initiations;
    svc_vpn_resume();
    turns(1000);
    REQUIRE(state() == VPN_CONNECTED && initiations == sessions && pool_free());
    done();

    /* A resume with no pause before it, while the tunnel comes back, does
     * not open the pool. */
    world(true);
    connect();
    take();
    turns(1000);
    svc_vpn_resume();
    turns(20);
    svc_vpn_resume();
    REQUIRE(!pool_free());
    held_until(VPN_CONNECTED, 60000);
    done();

    /* Taken again while it comes back: the hold is the taker's now, and
     * the old start's end does not open it. */
    world(true);
    connect();
    take();
    link_down();
    turns(1000);
    svc_vpn_resume();
    turns(100);
    take();
    REQUIRE(!vpn_busy() && !pool_free());
    link_up();
    turns(200);
    svc_vpn_resume();
    held_until(VPN_CONNECTED, 60000);
    REQUIRE(!leaks);
    done();
}

static unsigned counted;
static bool was_cancelled;

/* Five sleeps, counted, and whether one of them was cut short. */
static void counting(void *arg)
{
    (void)arg;
    for (unsigned i = 0; i < 5; ++i) {
        vTaskDelay(20);
        was_cancelled |= s3_fiber_cancelled();
        ++counted;
    }
    vTaskDelete(NULL);
}

/* A hold is about new tasks: what runs goes on to its own end. */
static void runs_on(TaskFunction_t except)
{
    TaskHandle_t t = NULL;
    counted = 0;
    was_cancelled = false;
    REQUIRE(create(counting, &t) == pdPASS);
    turns(30);
    REQUIRE(counted == 1);
    svc_tasks_hold(true, except);
    REQUIRE(live_tasks() == 1);
    turns(40);
    REQUIRE(counted >= 2 && counted < 5 && !was_cancelled && live_tasks() == 1);
    turns(100);
    REQUIRE(counted == 5 && !was_cancelled && !live_tasks());
    REQUIRE(create(nothing, NULL) == pdFAIL);
    svc_tasks_hold(false, NULL);
    REQUIRE(create(nothing, NULL) == pdPASS);
    turns(10);
}

/* The pool alone: who is refused, what a refusal leaves untouched, and
 * what runs already. */
static void held_pool(void)
{
    world(true);
    TaskHandle_t t = NULL;
    svc_tasks_hold(true, NULL);
    REQUIRE(create(nothing, &t) == pdFAIL && !t);
    REQUIRE(create(other, &t) == pdFAIL && !t);
    REQUIRE(!live_tasks() && !svc_room_stats().leases);
    svc_tasks_hold(true, other);
    REQUIRE(create(nothing, &t) == pdFAIL);
    REQUIRE(create(other, &t) == pdPASS);
    /* The static stack is taken: a refusal borrows none either. */
    REQUIRE(create(nothing, NULL) == pdFAIL && !svc_room_stats().leases);
    REQUIRE(create(other, NULL) == pdPASS);
    REQUIRE(svc_room_stats().leases == 1);
    turns(10);
    svc_tasks_hold(true, nothing); /* the last call counts */
    REQUIRE(create(other, NULL) == pdFAIL && pool_free());
    svc_tasks_hold(true, NULL);
    REQUIRE(!pool_free());
    svc_tasks_hold(false, NULL);
    REQUIRE(pool_free() && create(other, NULL) == pdPASS);
    turns(10);
    runs_on(NULL);
    runs_on(other);
    done();
}

static unsigned woke[2];

static bool never(void *arg)
{
    (void)arg;
    return false;
}

/* Parked on a condition with a lease of the room, or asleep. */
static void parked(void *arg)
{
    (void)arg;
    void *lease = svc_room_borrow(256);
    s3_fiber_park(never, NULL, S3_FIBER_FOREVER);
    ++woke[0];
    svc_room_return(lease);
    vTaskDelete(NULL);
}

static void sleeping(void *arg)
{
    (void)arg;
    svc_conn_t *c = svc_conn_take(); /* left for the pool to take back */
    (void)c;
    vTaskDelay(60000);
    ++woke[1];
    vTaskDelete(NULL);
}

static void ready_task(void *arg)
{
    (void)arg;
    vTaskDelay(1000);
    vTaskDelete(NULL);
}

static void end(void)
{
    static const TaskFunction_t pairs[][2] = {
        {parked, ready_task}, {sleeping, parked}, {ready_task, sleeping},
    };
    for (unsigned i = 0; i < sizeof pairs / sizeof pairs[0]; ++i) {
        world(true);
        REQUIRE(!svc_tasks_end());
        woke[0] = woke[1] = 0;
        TaskHandle_t a, b;
        REQUIRE(create(pairs[i][0], &a) == pdPASS);
        turn(); /* the first one parks or sleeps, the second stays ready */
        REQUIRE(create(pairs[i][1], &b) == pdPASS);
        s3_fiber_state_t was[2] = {svc_task(0)->state, svc_task(1)->state};
        REQUIRE(was[0] == S3_FIBER_PARKED && was[1] == S3_FIBER_READY);
        REQUIRE(svc_tasks_end() == 2 && svc_tasks_end() == 2);
        /* Nothing was stepped. */
        REQUIRE(!woke[0] && !woke[1]);
        REQUIRE(svc_task(0)->state == was[0] && svc_task(1)->state == was[1]);
        turns(10);
        REQUIRE(!svc_tasks_end() && !live_tasks());
        done();
        REQUIRE(svc_room_recall() && !svc_room_stats().lent);
        svc_room_lend(page, sizeof page);
    }
}

static void keys(void)
{
    uint8_t secret[32], public_key[32];
    char device[45], remote[45];
    peer_keys(secret, public_key);
    peer_base64(secret, device);
    peer_public(secret, peer.peer);
    peer_keys(peer.secret, peer.public_key);
    peer_base64(peer.public_key, remote);
    static const char text[] = "[Interface]\nPrivateKey = %s\nAddress = 10.9.0.2/24\n"
                               "[Peer]\nPublicKey = %s\nAllowedIPs = 10.9.0.0/24\nEndpoint = %s:51820\n";
    snprintf(by_address, sizeof by_address, text, device, remote, "10.0.0.1");
    snprintf(by_name, sizeof by_name, text, device, remote, "vpn.example.test");
    snprintf(unknown_name, sizeof unknown_name, text, device, remote, "gone.example.test");
    /* The point of order one: it shares no secret with any key. */
    snprintf(no_secret, sizeof no_secret, text, device, "AQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=",
             "10.0.0.1");
}

/* ---- The arena ------------------------------------------------------------- */

/* The tunnel, the tasks, the room and the TCP stack are the real ones. No
 * music plays, Wi-Fi and the heap have nothing to let go, and the page does
 * what app_host.c does. */
void s3_play_refuse(bool refuse)
{
    (void)refuse;
}

void s3_play_stop(void) {}

bool s3_play_open(void)
{
    return false;
}

uint8_t *s3_app_buffer(unsigned size)
{
    REQUIRE(size == OS_APP_PAGE);
    return svc_room_recall() ? page : NULL;
}

unsigned svc_heap_used(void)
{
    return 0;
}

bool s3_wifi_close(unsigned who)
{
    (void)who;
    return true;
}

void s3_wifi_open(unsigned who)
{
    (void)who;
}

static bool connected_through;

/* A service with a connection through the tunnel that it has not finished
 * with: it closes it when it is cancelled. */
static void keeper(void *arg)
{
    (void)arg;
    asked = svc_tcp_open("10.9.0.1", ECHO);
    int want = SVC_TCP_WRITABLE;
    if (asked >= 0 && s3_fiber_park(ready, &want, 5000)) {
        connected_through = true;
        s3_fiber_park(never, NULL, S3_FIBER_FOREVER);
    }
    if (asked >= 0)
        svc_tcp_close(asked);
    vTaskDelete(NULL);
}

/* A service that is done with its connection outside the tunnel. */
static void leaver(void *arg)
{
    (void)arg;
    asked = svc_tcp_open("10.0.0.1", ECHO);
    int want = SVC_TCP_WRITABLE;
    if (asked >= 0 && s3_fiber_park(ready, &want, 5000))
        connected_through = true;
    if (asked >= 0)
        svc_tcp_close(asked);
    vTaskDelete(NULL);
}

/* The bytes of ram_arena from `from` to before `to` are all `value`. */
static bool all(size_t from, size_t to, uint8_t value)
{
    while (from < to)
        if (ram_arena[from++] != value)
            return false;
    return true;
}

/* A tunnel that is up, the arena taken from under it and given back: with
 * nothing else going on, with a connection open through the tunnel, and with
 * one outside it that is closed on this side and still waits for the peer's
 * FIN. */
static void arena(void)
{
    enum { QUIET, THROUGH, LINGERING };
    for (int what = QUIET; what <= LINGERING; ++what) {
        world(true);
        connect();
        run_request();
        if (what == LINGERING) {
            mute_close = true;
            connected_through = false;
            REQUIRE(create(leaver, NULL) == pdPASS);
            turns(200);
            REQUIRE(connected_through && !live_tasks() && svc_stack_busy() == 1 && !resets);
        }
        if (what == THROUGH) {
            connected_through = false;
            REQUIRE(create(keeper, NULL) == pdPASS);
            for (unsigned i = 0; i < 1000 && !connected_through; ++i)
                turn();
            REQUIRE(connected_through && svc_stack_busy() == 1 && !leaks);
        }

        memset(ram_arena, 0x5a, sizeof ram_arena);
        uint32_t since = now;
        s3_arena_t got;
        while ((got = s3_arena_take(now, 64)) == S3_ARENA_WAIT && now - since < 2 * S3_ARENA_WAIT_MS)
            turn();
        REQUIRE(got == S3_ARENA_READY && now - since < S3_ARENA_WAIT_MS);
        REQUIRE(state() == VPN_OFF && !vpn_busy() && !live_tasks() && !svc_stack_busy());
        svc_room_stats_t room = svc_room_stats();
        REQUIRE(!room.used && !room.leases && !room.lent && !room.waiting);
        REQUIRE(all(0, ARENA_BYTES, 0) && all(ARENA_BYTES, sizeof ram_arena, 0x5a));
        /* A lingering handle was reset, not waited for. */
        turns(20);
        REQUIRE(what != LINGERING || resets == 1);
        mute_close = false;

        /* The page is the arena's: a write to it, or to the room's
         * connection or the TCP buffers, which their own files poison,
         * stops the test. */
        s3_idle(page, sizeof page);
        REQUIRE(create(request, NULL) == pdFAIL && !pool_free());
        unsigned sessions = initiations;
        turns(SVC_STACK_LINGER + 1000);
        REQUIRE(initiations == sessions && !leaks && !svc_stack_busy());
        REQUIRE(all(0, ARENA_BYTES, 0));
        s3_busy(page, sizeof page);

        s3_arena_give();
        REQUIRE(state() == VPN_STARTING);
        held_until(VPN_CONNECTED, 60000);
        REQUIRE(initiations > sessions && !leaks);
        unsigned inside = inner_packets;
        svc_room_lend(page, sizeof page); /* as the next app's open does */
        run_request();
        REQUIRE(inner_packets > inside && !leaks);
        done();
    }
}

int main(void)
{
    keys();
    svc_room_lend(page, sizeof page);
    held_pool();
    end();
    control();
    plain();
    up();
    starting();
    errors();
    mode();
    closed();
    order();
    arena();
    printf("svc vpn: %u s of virtual time\n", now / 1000);
    TEST_END();
}
