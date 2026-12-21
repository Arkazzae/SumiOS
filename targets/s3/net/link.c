/* The cable on the shared IPv4 stack. One private link: 192.168.77.1/30,
 * no gateway, no DNS server, no forwarding. Only the host's own MAC
 * address is heard. HTTP connections are polled between input and
 * output, so an answer carries the ACK of its request. */
#include "internal.h"

static uint8_t *usb_buffer(void *context)
{
    s3_net_t *net = context;
    return net->failed || net->broken ? NULL : ncm_transmit();
}

static bool usb_submit(void *context, unsigned size)
{
    s3_net_t *net = context;
    /* Nothing leaves after the random source failed. */
    if (net->failed || net->broken)
        return false;
    if (!ncm_submit(size))
        net->broken = true;
    return !net->broken;
}

static unsigned usb_receive(void *context, const uint8_t **frame)
{
    s3_net_t *net = context;
    unsigned size;
    while ((size = ncm_receive(frame)))
        if (size >= 14 && !memcmp(*frame + 6, net->peer, 6))
            return size;
    return 0;
}

static const ip_link_ops_t usb_ops = {usb_buffer, usb_submit, usb_receive};

static void dhcp_server(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    s3_net_t *net = context;
    if (d->source_port != 68 || d->destination == PORTAL_MDNS_GROUP || d->size < 240 ||
        d->size > USB_DHCP_LIMIT || memcmp(d->data + 28, net->peer, 6))
        return;
    uint8_t reply[USB_DHCP_LIMIT];
    memcpy(reply, d->data, d->size);
    if (usb_dhcp(reply, d->size))
        ip_udp_send(&net->ip, socket, UINT32_MAX, 68, reply, USB_DHCP_REPLY);
}

static void announce(s3_net_t *net, const portal_mdns_packet_t *p)
{
    if (p->address != PORTAL_MDNS_GROUP && p->address != USB_PEER)
        return;
    int result = ip_udp_send(&net->ip, &net->mdns, p->address, p->port, p->data, p->size);
    if (result == IP_AGAIN) {
        if (p != &net->pending)
            memcpy(&net->pending, p, sizeof *p);
        net->queued = true;
    } else {
        net->queued = false;
    }
}

static void mdns_input(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)socket;
    s3_net_t *net = context;
    portal_mdns_packet_t answer;
    if (d->source == USB_PEER && d->source_port &&
        (d->destination == PORTAL_MDNS_GROUP || d->destination == USB_ADDRESS) &&
        portal_mdns_receive(&net->dns, d->data, d->size, d->source, d->source_port, &answer))
        announce(net, &answer);
}

void net_start(s3_net_t *net, const uint8_t seed[32])
{
    ip_init(&net->ip, seed, 0);
    net->link = (ip_link_t){.ops = &usb_ops, .context = net, .private = true,
                            .group = PORTAL_MDNS_GROUP};
    memcpy(net->link.mac, net->mac, 6);
    ip_attach(&net->ip, &net->link);
    ip_udp_open(&net->ip, &net->dhcp, &net->link, 67, dhcp_server, net);
    ip_udp_open(&net->ip, &net->mdns, &net->link, PORTAL_MDNS_PORT, mdns_input, net);
    for (unsigned i = 0; i < CLIENTS; ++i) {
        client_t *c = &net->clients[i];
        ip_tcp_init(&c->tcp, c->rx, sizeof c->rx, c->tx, sizeof c->tx);
        net->pool[i] = &c->tcp;
    }
    ip_tcp_listen(&net->ip, &net->web, &net->link, 80, net->pool, CLIENTS);
}

void net_begin(s3_net_t *net, uint32_t now)
{
    net->link.up = true;
    ip_configure(&net->ip, &net->link, USB_ADDRESS, 0xfffffffc, 0);
    ip_arp_add(&net->ip, &net->link, USB_PEER, net->peer);
    portal_mdns_begin(&net->dns, "sumi", USB_ADDRESS);
    net->last_dns = now;
}

static void serve(s3_net_t *net, client_t *c)
{
    ip_tcp_t *t = &c->tcp;
    http_t *h = &c->http;
    if (t->state == IP_TCP_FREE || t->state == IP_TCP_SYN_RECEIVED)
        return;
    if (!c->busy || c->generation != t->generation) {
        http_cancel(h);
        memset(h, 0, sizeof *h);
        c->generation = t->generation;
        c->busy = true;
        c->closing = false;
        ip_tcp_deadline(t, net->now + QUIET);
    }
    if (t->state == IP_TCP_CLOSED) {
        http_cancel(h);
        memset(h, 0, sizeof *h);
        c->busy = false;
        ip_tcp_release(t);
        return;
    }
    /* Bytes after the request are read and dropped, never parsed again. */
    const uint8_t *data;
    size_t size;
    while ((size = ip_tcp_peek(t, &data))) {
        if (h->state != REPLY)
            http_input(net, h, data, size);
        ip_tcp_consume(t, size);
        ip_tcp_deadline(t, net->now + QUIET);
    }
    if (net->failed)
        return;
    /* A client may half-close after its request, not before. */
    if ((ip_tcp_events(t) & IP_TCP_EOF) && h->state != REPLY) {
        ip_tcp_abort(&net->ip, t);
        return;
    }
    if (h->state != REPLY || c->closing)
        return;
    uint8_t *space;
    size_t room = ip_tcp_space(t, &space);
    if (room) {
        int count = http_output(net, h, space, room);
        if (count < 0) {
            ip_tcp_abort(&net->ip, t);
            return;
        }
        ip_tcp_commit(t, count);
        if (count)
            ip_tcp_deadline(t, net->now + QUIET);
    }
    if (!h->left && !h->file_left) {
        ip_tcp_close(t);
        c->closing = true;
    }
}

void net_step(s3_net_t *net, uint32_t now)
{
    net->now = now;
    ip_input(&net->ip, now);
    for (unsigned i = 0; i < CLIENTS && !net->failed; ++i)
        serve(net, &net->clients[i]);
    if (net->failed)
        return;
    ip_output(&net->ip, now);
    if (net->queued) {
        announce(net, &net->pending);
        if (net->queued)
            return;
    }
    uint32_t elapsed = now - net->last_dns;
    net->last_dns = now;
    portal_mdns_packet_t packet;
    if (portal_mdns_time(&net->dns, elapsed, &packet))
        announce(net, &packet);
}

void net_stop(s3_net_t *net)
{
    for (unsigned i = 0; i < CLIENTS; ++i)
        http_cancel(&net->clients[i].http);
    ip_clear(&net->ip);
}
