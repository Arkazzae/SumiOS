/* The release VPN service (components/vpn/include/vpn/vpn.h) on the
 * native network, behind the release os_vpn_* calls in
 * components/system/src/vpn.c. WireGuard runs on the client in ../wg,
 * OpenVPN is the release's profile check, and Tailscale is not ported.
 *
 * - A start runs a short task: the profile from the card (/vpn/wg0.conf,
 *   parsed by the release wg_profile.c), the service link and the clock,
 *   the endpoint through the resolver, the release's route checks
 *   (wg_transport.c). Then the keys go into the client, every copy is
 *   wiped and the task ends, so no task slot is held for the session.
 * - From then on the session runs from the network's scheduler turn
 *   (svc_vpn_step) and the UDP callback, like the stack itself. It goes
 *   on after the app closes, as the release's does after G0.
 * - The tunnel is a layer-3 link on the service stack with an MTU of
 *   1,420. It routes AllowedIPs, never a default route. An outgoing
 *   packet is written straight into the service link's transmit buffer
 *   behind room for the WireGuard header and sealed in place. An incoming
 *   one is opened in place in the received frame and handed to the stack
 *   at once, so the tunnel has no packet buffers of its own.
 * - Inbound packets must come from AllowedIPs and be addressed to the
 *   tunnel's own address (cryptokey routing), as the release filters.
 * - The status follows the release: STARTING until a session is up,
 *   CONNECTED with the address and one peer, TIMEOUT 30 s without one
 *   (wg_progress), NO_WIFI when the service link goes.
 * - A large app pauses the tunnel and resumes it (vpn.h). Until it is
 *   connected again, or its start or session has failed, only its own
 *   task may start: a request made earlier would go out beside it. */
#include <string.h>
#include "net.h"
#include "stack.h"
#include "svc.h"
#include "tasks.h"
#include "room.h"
#include "vpn.h"
#include "../ip/internal.h"
#include "../wg/wg.h"
#include "../../../components/vpn/wg.h"
#include "freertos/task.h"
#include "radio/radio.h"

#ifndef SVC_VPN_BUDGET
#define SVC_VPN_BUDGET 32 /* X25519 ladder steps per scheduler turn, 510 a multiplication */
#endif
enum {
    VPN_MTU = 1420,
    WG_PROFILE_MAX = 4096,     /* as the release reads */
    OPENVPN_PROFILE_MAX = 16384,
    VPN_WAIT_STEP = 200,       /* ms between checks for the link, as the release */
    VPN_WAIT_TRIES = 150,
};

static struct {
    wg_t wg;
    ip_udp_t outer;
    ip_link_t link;
    ip_stack_t *ip;
    TaskHandle_t task;
    uint8_t *frame;              /* the inner frame handed out by tun_buffer */
    int64_t clock_us;            /* for wg_progress */
    uint32_t now, endpoint, local, network, mask;
    uint16_t port;
    wg_progress_t progress;
    uint8_t state, mode;         /* vpn_state_t xor VPN_OFF, so zero is off; vpn_mode_t */
    bool busy, stop, portal, running;
    uint8_t paused;              /* 0, or 1 + what to start again: 0 nothing, else the mode + 1 */
    bool radio;                  /* Wi-Fi is held for the session */
    bool holding;                /* the task pool is held by svc_vpn_resume */
} v;

static vpn_state_t state(void)
{
    return (vpn_state_t)(v.state ^ VPN_OFF);
}

static void set_state(vpn_state_t s)
{
    v.state = (uint8_t)(s ^ VPN_OFF);
}

/* The tunnel that came back is up, or will not be: let the other tasks
 * start. A hold that someone else made stays. */
static void release(void)
{
    if (v.holding) {
        v.holding = false;
        svc_tasks_hold(false, NULL);
    }
}

/* The start or the session is over: Wi-Fi may go off again. */
static void idle(void)
{
    v.busy = false;
    if (v.radio) {
        v.radio = false;
        wifi_release();
    }
}

static void step(uint32_t now);
static uint32_t due_in(uint32_t now);

static void teardown(void)
{
    if (!v.running)
        return;
    svc_stack_tunnel(NULL);
    ip_detach(v.ip, &v.link);
    ip_udp_close(v.ip, &v.outer);
    wg_stop(&v.wg);
    svc_net_hook(NULL, NULL);
    v.running = false;
    v.frame = NULL;
}

/* The tunnel link. The stack never polls it (ip_input skips tunnels). */
static uint8_t *tun_buffer(void *context)
{
    (void)context;
    if (!wg_up(&v.wg, v.ip->now)) {
        wg_want(&v.wg, v.ip->now);
        return NULL;
    }
    int error;
    uint8_t *space = ip_udp_space(v.ip, &v.outer, v.endpoint, &error);
    /* The inner frame's 14-byte header ends where the payload goes. */
    v.frame = space ? space + WG_HEAD - 14 : NULL;
    return v.frame;
}

static bool tun_submit(void *context, unsigned size)
{
    (void)context;
    if (!v.frame || size < 14 + 20)
        return false;
    uint8_t *packet = v.frame + 14;
    unsigned total = be16(packet + 2);
    v.frame = NULL;
    if (total < 20 || total > size - 14 || total > VPN_MTU)
        return false;
    size_t n = wg_seal(&v.wg, v.ip->now, packet - WG_HEAD, total);
    return n && ip_udp_commit(v.ip, &v.outer, v.endpoint, v.port, n) == IP_OK;
}

static unsigned tun_receive(void *context, const uint8_t **frame)
{
    (void)context;
    (void)frame;
    return 0;
}

static const ip_link_ops_t tun_ops = {tun_buffer, tun_submit, tun_receive};

static void wg_send(void *context, const uint8_t *data, size_t size)
{
    (void)context;
    /* A handshake message or keepalive that ARP holds back is resent by
     * the client's own timers. */
    ip_udp_send(v.ip, &v.outer, v.endpoint, v.port, data, size);
}

static int64_t utc_us(void)
{
    return svc_utc() * 1000000;
}

static void wg_random(void *out, size_t size)
{
    svc_random(out, size);
}

static const wg_ops_t wg_ops = {wg_send, wg_random, utc_us, NULL};

/* A datagram from the endpoint, opened in place: the frame is the link
 * driver's receive buffer, which nothing reads after this callback. */
static void outer_receive(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)context;
    (void)socket;
    if (!v.running || d->source != v.endpoint || d->source_port != v.port)
        return;
    uint8_t *plain;
    int n = wg_receive(&v.wg, v.ip->now, (uint8_t *)d->data, d->size, &plain);
    if (n < 20 || plain[0] >> 4 != 4)
        return;
    uint32_t source = be32(plain + 12);
    if ((source & v.mask) != v.network || be32(plain + 16) != v.local)
        return;
    ip_deliver(v.ip, &v.link, plain, (size_t)n);
}

/* What the app sees. */
void vpn_status(vpn_status_t *out)
{
    memset(out, 0, sizeof *out);
    if (v.portal) {
        out->state = VPN_PORTAL;
        return;
    }
    out->state = state();
    if (state() == VPN_CONNECTED) {
        uint32_t a = v.local;
        char *p = out->ip;
        for (int i = 3; i >= 0; --i) {
            unsigned b = (a >> (8 * i)) & 255;
            if (b >= 100)
                *p++ = (char)('0' + b / 100);
            if (b >= 10)
                *p++ = (char)('0' + b / 10 % 10);
            *p++ = (char)('0' + b % 10);
            if (i)
                *p++ = '.';
        }
        *p = 0;
        out->peers = 1;
    }
}

vpn_mode_t vpn_mode(void)
{
    return (vpn_mode_t)v.mode;
}

bool vpn_busy(void)
{
    return v.busy;
}

bool vpn_stopping(void)
{
    return v.stop;
}

bool vpn_online(void)
{
    return svc_net_online();
}

void vpn_publish(const vpn_status_t *status)
{
    if (!v.stop)
        set_state(status->state);
}

void vpn_wipe(void *data, size_t size)
{
    volatile unsigned char *p = data;
    while (size--)
        *p++ = 0;
}

bool vpn_portal_hold(bool hold)
{
    bool ok = !hold || !v.busy;
    if (ok)
        v.portal = hold;
    return ok;
}

/* Waits on the task. False when stopped or out of tries. */
static bool wait_for(bool (*ready)(void))
{
    for (unsigned i = 0; i < VPN_WAIT_TRIES; ++i) {
        if (v.stop || s3_fiber_cancelled())
            return false;
        if (ready())
            return true;
        vTaskDelay(pdMS_TO_TICKS(VPN_WAIT_STEP));
    }
    return false;
}

static bool underlay(uint32_t a)
{
    unsigned top = a >> 24;
    return top && top != 127 && top < 224 && a != 0xffffffffu;
}

static vpn_state_t resolve(const char *host, uint32_t *address)
{
    dns_query_t query;
    int e = dns_resolve(svc_net_dns(), &query, host, s3_fiber_now());
    while (e == IP_AGAIN) {
        if (v.stop || !s3_fiber_sleep(20)) {
            dns_cancel(&query);
            return VPN_OFF;
        }
        e = dns_step(&query, s3_fiber_now());
    }
    if (e != IP_OK)
        return VPN_DNS_FAILED;
    *address = query.address;
    return VPN_STARTING;
}

static bool dotted(const char *s, uint32_t *out)
{
    uint32_t a = 0;
    for (int part = 0; part < 4; ++part) {
        unsigned n = 0, digits = 0;
        for (; *s >= '0' && *s <= '9' && digits < 4; ++s, ++digits)
            n = n * 10 + (unsigned)(*s - '0');
        if (!digits || n > 255 || *s != (part < 3 ? '.' : 0))
            return false;
        a = a << 8 | n;
        if (part < 3)
            ++s;
    }
    *out = a;
    return true;
}

/* From the parsed profile to a running client. */
static vpn_state_t start(wg_config_t *c)
{
    /* Until the session ends, as in the release: nobody else may be online. */
    v.radio = true;
    wifi_hold();
    if (!wait_for(vpn_online))
        return v.stop ? VPN_OFF : VPN_NO_WIFI;
    /* TAI64N needs the wall clock, which SNTP sets once online. */
    if (!wait_for(svc_net_clock_set))
        return v.stop ? VPN_OFF : VPN_TIMEOUT;
    uint32_t endpoint;
    if (!dotted(c->host, &endpoint)) {
        vpn_state_t r = resolve(c->host, &endpoint);
        if (r != VPN_STARTING)
            return r;
    }
    ip_link_t *lan = svc_net_link();
    if (!lan || !lan->address)
        return VPN_NO_WIFI;
    if (!underlay(endpoint) ||
        !wg_route_ok(c->local, c->network, c->mask, endpoint, lan->address, lan->mask))
        return VPN_UNSUPPORTED;
    uint8_t secret[32], peer[32], psk[32];
    vpn_state_t result = VPN_INVALID_PROFILE;
    if (wg_key_decode(c->secret, secret) && wg_key_decode(c->public_key, peer) &&
        (!c->psk[0] || wg_key_decode(c->psk, psk))) {
        result = VPN_ERROR;
        v.ip = svc_net_stack();
        v.endpoint = endpoint;
        v.port = c->port;
        v.local = c->local;
        v.network = c->network;
        v.mask = c->mask;
        v.link = (ip_link_t){.ops = &tun_ops, .mac = {2, 0, 0x57, 0x47, 0, 1}, .up = true,
                             .tunnel = true, .mtu = VPN_MTU};
        if (!v.stop && ip_udp_open(v.ip, &v.outer, lan, 0, outer_receive, NULL) == IP_OK) {
            if (ip_attach(v.ip, &v.link)) {
                /* A /32 AllowedIPs is the peer itself; a wider one holds us. */
                ip_configure(v.ip, &v.link, c->local, c->mask, c->network);
                svc_stack_tunnel(&v.link);
                v.now = s3_fiber_now();
                wg_start(&v.wg, &wg_ops, secret, peer, c->psk[0] ? psk : NULL, c->keepalive, v.now);
                v.progress = (wg_progress_t){0};
                v.clock_us = 0;
                v.running = true;
                svc_net_hook(step, due_in);
                result = VPN_STARTING;
            } else {
                ip_udp_close(v.ip, &v.outer);
            }
        }
    }
    vpn_wipe(secret, sizeof secret);
    vpn_wipe(peer, sizeof peer);
    vpn_wipe(psk, sizeof psk);
    return result;
}

static vpn_state_t setup(vpn_mode_t mode)
{
    if (mode == VPN_TAILSCALE)
        return VPN_UNSUPPORTED;
    if (mode == VPN_OPENVPN) {
        /* The release's structural check of a profile up to 16 KiB, on a
         * lease from the open app's page. */
        char *text = svc_room_borrow(OPENVPN_PROFILE_MAX + 1);
        if (!text)
            return VPN_NO_MEMORY;
        int n = vpn_read_profile(mode, text, OPENVPN_PROFILE_MAX);
        vpn_state_t r = n > 0 ? vpn_openvpn_profile(text, (size_t)n) : n ? VPN_INVALID_PROFILE : VPN_NO_PROFILE;
        vpn_wipe(text, OPENVPN_PROFILE_MAX + 1);
        svc_room_return(text);
        return r;
    }
    char text[WG_PROFILE_MAX + 1];
    wg_config_t config;
    memset(&config, 0, sizeof config);
    int n = vpn_read_profile(mode, text, WG_PROFILE_MAX);
    vpn_state_t r = n ? VPN_INVALID_PROFILE : VPN_NO_PROFILE;
    if (n > 0) {
        text[n] = 0;
        r = wg_parse(&config, text, (size_t)n);
    }
    vpn_wipe(text, sizeof text);
    if (r == VPN_STARTING && !v.stop)
        r = start(&config);
    vpn_wipe(&config, sizeof config);
    return r;
}

static void worker(void *arg)
{
    (void)arg;
    vpn_state_t r = setup((vpn_mode_t)v.mode);
    if (v.stop) {
        teardown();
        r = VPN_OFF;
    }
    set_state(r);
    if (!v.running) {
        idle();
        release();
    }
    v.task = NULL;
    vTaskDelete(NULL);
}

bool vpn_start(vpn_mode_t mode)
{
    if ((unsigned)mode > VPN_OPENVPN || v.portal || v.busy)
        return false;
    v.mode = (uint8_t)mode;
    v.busy = true;
    v.stop = false;
    set_state(VPN_STARTING);
    if (xTaskCreatePinnedToCore(worker, "vpn", SVC_TASK_ASK, NULL, 3, &v.task, 0) != pdPASS) {
        v.task = NULL;
        v.busy = false;
        set_state(VPN_NO_MEMORY);
        return false;
    }
    return true;
}

bool vpn_connect(void)
{
    return vpn_start(VPN_TAILSCALE);
}

static void halt(void)
{
    v.stop = true;
    if (v.task)
        vTaskDelete(v.task); /* its waits fail at once; it ends at its next step */
    teardown();
    if (!v.task)
        idle();
    set_state(v.task ? VPN_STOPPING : VPN_OFF);
}

bool vpn_disconnect(void)
{
    if (v.portal)
        return false;
    /* Also during a pause: there is nothing to start again. */
    if (v.paused)
        v.paused = 1;
    halt();
    release();
    return true;
}

void svc_vpn_pause(void)
{
    if (v.paused)
        return;
    /* Whoever pauses holds the pool itself, so a hold of an earlier
     * resume is no longer this file's to end. */
    v.holding = false;
    v.paused = 1;
    if (v.busy && !v.stop) {
        v.paused = (uint8_t)(2 + v.mode);
        halt();
    }
}

void svc_vpn_resume(void)
{
    unsigned paused = v.paused;
    v.paused = 0;
    if (paused < 2) {
        if (!v.holding)
            svc_tasks_hold(false, NULL);
        return;
    }
    /* A cancelled start that has had no turn yet ends at its next step. */
    if (v.task) {
        s3_fiber_t *f = svc_task_fiber(v.task);
        s3_fiber_step(f, f->now);
    }
    v.holding = true;
    svc_tasks_hold(true, worker);
    if (!vpn_start((vpn_mode_t)(paused - 2)))
        release();
}

/* Only Tailscale keeps node keys, and it is not ported. */
bool vpn_forget(void)
{
    if (v.portal || (v.busy && v.mode != VPN_TAILSCALE))
        return false;
    return vpn_disconnect();
}

static void step(uint32_t now)
{
    if (!v.running)
        return;
    v.clock_us += (int64_t)(uint32_t)(now - v.now) * 1000;
    v.now = now;
    if (!svc_net_online()) {
        teardown();
        idle();
        set_state(VPN_NO_WIFI);
        release();
        return;
    }
    wg_tick(&v.wg, now, SVC_VPN_BUDGET);
    bool was = v.progress.connected;
    vpn_state_t s = wg_progress(&v.progress, v.clock_us + 1, wg_up(&v.wg, now), v.link.up);
    if (s == VPN_TIMEOUT || (!v.wg.ready && v.wg.work == 0)) {
        /* No session in 30 s, or a static key that gives no secret. */
        teardown();
        idle();
        set_state(s == VPN_TIMEOUT ? VPN_TIMEOUT : VPN_INVALID_PROFILE);
        release();
        return;
    }
    if (was != v.progress.connected || state() == VPN_STARTING)
        set_state(s);
    if (v.progress.connected)
        release();
}

static uint32_t due_in(uint32_t now)
{
    if (!v.running)
        return UINT32_MAX;
    uint32_t d = wg_due(&v.wg, now);
    return d < 500 ? d : 500;
}

#ifdef SVC_VPN_TEST
const wg_t *svc_vpn_client(void)
{
    return v.running ? &v.wg : NULL;
}
#endif
