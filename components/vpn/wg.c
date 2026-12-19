/* A single direct WireGuard peer, using the same external UDP path as MicroLink.
 * No global socket-mode changes when switching between the two clients. */
#include "wg.h"
#include <errno.h>
#include <string.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "lwip/tcpip.h"
#include "lwip/udp.h"
#include "wireguardif.h"
#include "wireguard-filter.h"

#if !LWIP_ESP_NETIF_DATA
#error "ESP-IDF needs separate netif client data for WireGuard. Rebuild with fresh VPN defaults."
#endif
#if LWIP_TCPIP_CORE_LOCKING
#error "VPN teardown requires tcpip_callback_wait to queue a mailbox barrier."
#endif

/* Upstream also declares this externally in ml_wg_mgr.c. Takes ownership of p. */
extern void wireguardif_network_rx(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                                  const ip_addr_t *addr, u16_t port);

typedef struct {
    struct netif net;
    netif_output_fn output;
    QueueHandle_t tx;
    uint32_t local, mask, network, endpoint; /* Network byte order. */
    uint16_t port;
    uint8_t peer;
    vpn_state_t result;
} tunnel_t;

/* Called both by tcpip_thread and by the worker. BSD send() on tcpip_thread
 * would wait for its own mailbox. Queue a bounded copy for the worker. */
static err_t enqueue(uint32_t ip, uint16_t port, const uint8_t *data, size_t len, void *ctx)
{
    tunnel_t *t = ctx;
    if (ip != t->endpoint || port != t->port || !len || len > 1500)
        return ERR_RTE;
    struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_RAM);
    if (!p)
        return ERR_MEM;
    memcpy(p->payload, data, len);
    if (xQueueSend(t->tx, &p, 0) != pdTRUE) {
        pbuf_free(p);
        return ERR_MEM;
    }
    return ERR_OK;
}

static bool inbound(void *ctx, const uint8_t *packet, size_t len)
{
    const tunnel_t *t = ctx;
    return len >= 20 && packet[0] >> 4 == 4 && !memcmp(packet + 16, &t->local, 4);
}

/* wireguardif_init runs on the larger worker stack. netif_add resets these
 * fields before it calls us, so restore the prepared device and its output. */
static err_t prepared(struct netif *net)
{
    tunnel_t *t = (tunnel_t *)net;
    net->name[0] = 'w';
    net->name[1] = 'g';
    net->output = t->output;
    net->mtu = WIREGUARDIF_MTU;
    return ERR_OK;
}

static void attach(void *arg)
{
    tunnel_t *t = arg;
    struct netif *lan = netif_default;
    if (!lan || !netif_is_up(lan) || !netif_is_link_up(lan)) {
        t->result = VPN_NO_WIFI;
        return;
    }
    uint32_t lan_mask = netif_ip4_netmask(lan)->addr;
    uint32_t lan_ip = netif_ip4_addr(lan)->addr;
    if (!wg_route_ok(t->local, t->network, t->mask, t->endpoint, lan_ip, lan_mask)) {
        t->result = VPN_UNSUPPORTED;
        return;
    }
    ip4_addr_t ip = {.addr = t->local}, mask = {.addr = t->mask};
    /* lwIP matches a non-broadcast point-to-point gateway as a host route. */
    ip4_addr_t gateway = {.addr = t->mask == UINT32_MAX ? t->network : 0};
    t->output = t->net.output;
    if (!netif_add(&t->net, &ip, &mask, &gateway, t->net.state, prepared, tcpip_input)) {
        t->result = VPN_ERROR;
        return;
    }
    netif_set_up(&t->net);
    t->result = VPN_STARTING;
}

static void detach(void *arg)
{
    tunnel_t *t = arg;
    netif_set_link_down(&t->net);
    netif_set_down(&t->net);
    wireguardif_shutdown(&t->net);
    netif_remove(&t->net);
#if LWIP_NETIF_LOOPBACK
    struct pbuf *loop = t->net.loop_first;
    t->net.loop_first = t->net.loop_last = NULL;
    if (loop)
        pbuf_free(loop);
#endif
    wireguardif_free(&t->net);
}

static void drained(void *arg)
{
    (void)arg;
}

static void release_device(void *arg)
{
    wireguardif_free(&((tunnel_t *)arg)->net);
}

static vpn_state_t configure(tunnel_t *t, const wg_config_t *c)
{
    struct wireguardif_peer peer;
    wireguardif_peer_init(&peer);
    peer.public_key = c->public_key;
    ip_addr_set_ip4_u32_val(peer.allowed_ip, t->network);
    ip_addr_set_ip4_u32_val(peer.allowed_mask, t->mask);
    ip_addr_set_ip4_u32_val(peer.endpoint_ip, t->endpoint);
    peer.endport_port = t->port;
    peer.keep_alive = c->keepalive;
    uint8_t psk[32];
    size_t n = sizeof psk;
    vpn_state_t result = VPN_INVALID_PROFILE;
    if (!c->psk[0] || (wireguard_base64_decode(c->psk, psk, &n) && n == sizeof psk)) {
        peer.preshared_key = c->psk[0] ? psk : NULL;
        if (wireguardif_add_peer(&t->net, &peer, &t->peer) == ERR_OK &&
            t->peer != WIREGUARDIF_INVALID_INDEX)
            result = VPN_STARTING;
    }
    vpn_wipe(psk, sizeof psk);
    wireguardif_set_ip_filter(&t->net, inbound, NULL, t);
    wireguardif_set_udp_output(&t->net, enqueue, t);
    return result;
}

static vpn_state_t run(tunnel_t *t, int fd)
{
    if (wireguardif_connect(&t->net, t->peer) != ERR_OK)
        return VPN_ERROR;
    int64_t tick = 0;
    wg_progress_t progress = {0};
    ip_addr_t remote;
    ip_addr_set_ip4_u32_val(remote, t->endpoint);
    while (!vpn_stopping()) {
        int64_t now = esp_timer_get_time();
        if (now >= tick) {
            tick = now + 400000;
            if (!vpn_online())
                return VPN_NO_WIFI;
            wireguardif_periodic(&t->net);
            bool was = progress.connected;
            bool up = wireguardif_peer_is_up(&t->net, t->peer, NULL, NULL) == ERR_OK;
            vpn_state_t status = wg_progress(&progress, now, up, netif_is_link_up(&t->net));
            if (status == VPN_TIMEOUT)
                return status;
            if (was != progress.connected) {
                vpn_status_t next = {.state = status};
                if (progress.connected) {
                    ip4_addr_t ip = {.addr = t->local};
                    ip4addr_ntoa_r(&ip, next.ip, sizeof next.ip);
                    next.peers = 1;
                }
                vpn_publish(&next);
            }
        }
        struct pbuf *p;
        for (int i = 0; i < 6 && xQueueReceive(t->tx, &p, 0) == pdTRUE; ++i) {
            int sent = send(fd, p->payload, p->len, MSG_DONTWAIT);
            pbuf_free(p);
            if (sent < 0 && errno != EAGAIN && errno != ENOMEM && errno != ENOBUFS)
                return VPN_ERROR;
        }
        uint8_t packet[1501];
        int n = recv(fd, packet, sizeof packet, 0);
        if (n < 0 && errno != EAGAIN && errno != ETIMEDOUT && errno != EINTR)
            return VPN_ERROR;
        if (n >= 16 && n <= 1500) {
            p = pbuf_alloc(PBUF_RAW, n, PBUF_RAM);
            if (!p)
                return VPN_NO_MEMORY;
            memcpy(p->payload, packet, n);
            wireguardif_network_rx(t->net.state, NULL, p, &remote, t->port);
        }
    }
    return VPN_OFF;
}

vpn_state_t wg_session(wg_config_t *config)
{
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM};
    struct addrinfo *answer = NULL;
    if (getaddrinfo(config->host, NULL, &hints, &answer))
        return VPN_DNS_FAILED;
    struct sockaddr_in endpoint = *(struct sockaddr_in *)answer->ai_addr;
    freeaddrinfo(answer);
    endpoint.sin_port = htons(config->port);
    if (!wg_endpoint_ip4_is_valid_underlay(ntohl(endpoint.sin_addr.s_addr)))
        return VPN_UNSUPPORTED;
    if (vpn_stopping())
        return VPN_OFF;

    tunnel_t t = {.local = htonl(config->local), .network = htonl(config->network),
                  .mask = htonl(config->mask), .endpoint = endpoint.sin_addr.s_addr,
                  .port = config->port, .peer = WIREGUARDIF_INVALID_INDEX};
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0)
        return VPN_ERROR;
    vpn_state_t result = VPN_ERROR;
    struct timeval timeout = {.tv_usec = 20000};
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) ||
        connect(fd, (struct sockaddr *)&endpoint, sizeof endpoint))
        goto done;
    result = VPN_NO_MEMORY;
    t.tx = xQueueCreate(6, sizeof(struct pbuf *));
    if (!t.tx)
        goto done;
    struct wireguardif_init_data init = {.private_key = config->secret};
    t.net.state = &init;
    wireguardif_disable_socket_bind();
    if (wireguardif_init(&t.net) != ERR_OK)
        goto done;
    result = configure(&t, config);
    vpn_wipe(config, sizeof *config);
    bool attached = false;
    if (result == VPN_STARTING && !vpn_stopping()) {
        result = tcpip_callback_wait(attach, &t) == ERR_OK ? t.result : VPN_NO_MEMORY;
        attached = result == VPN_STARTING;
        if (attached)
            result = run(&t, fd);
    }
    vpn_publish(&(vpn_status_t){.state = VPN_STOPPING});
    /* Wait behind pending input/link callbacks before releasing any context. */
    while (tcpip_callback_wait(attached ? detach : release_device, &t) != ERR_OK)
        vTaskDelay(pdMS_TO_TICKS(50));
    /* Earlier input can post a loopback poll behind detach. The removed
     * interface cannot queue another, so drain that poll before t expires. */
    if (attached)
        while (tcpip_callback_wait(drained, NULL) != ERR_OK)
            vTaskDelay(pdMS_TO_TICKS(50));
done:
    if (t.tx) {
        struct pbuf *p;
        while (xQueueReceive(t.tx, &p, 0) == pdTRUE)
            pbuf_free(p);
        vQueueDelete(t.tx);
    }
    close(fd);
    return result;
}
