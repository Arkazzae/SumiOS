/* What carries the Portal, on the shared IPv4 code.
 *
 * The cable has a stack of its own with one private link: 192.168.77.1/30,
 * no gateway, no DNS server, no forwarding. Only the host is heard: its own
 * MAC address, and its IPv4 address or, before it has that, none.
 *
 * Wi-Fi is the link of the services on their stack: it has one MAC address,
 * one lease and one ARP table, and a second stack on it would refuse the
 * connections of the first. The Portal adds a listener and a socket to it,
 * both bound to that link, and hears only hosts of its subnet.
 *
 * HTTP connections are polled between input and output, so an answer carries
 * the ACK of its request. */
#include "internal.h"

/* What the services have in a build with Wi-Fi. */
#ifdef S3_WIFI_SHOWN
#define AIR_STACK svc_net_stack()
#define AIR_LINK svc_net_link()
#else
#define AIR_STACK NULL
#define AIR_LINK NULL
#endif

static ip_stack_t *stack(s3_net_t *net)
{
    return net->wifi ? AIR_STACK : &net->ip;
}

static ip_link_t *carrier(s3_net_t *net)
{
    return net->wifi ? net->air.link : &net->link;
}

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

/* The /30 has two more addresses, of the network and for everyone. The
 * shared stack would answer a connection from those. */
static bool from_host(const s3_net_t *net, const uint8_t *frame, unsigned size)
{
    static const uint8_t none[4], host[4] = {USB_PEER >> 24, USB_PEER >> 16 & 255, USB_PEER >> 8 & 255, USB_PEER & 255};
    if (size < 14 || memcmp(frame + 6, net->peer, 6))
        return false;
    if (frame[12] != 8 || frame[13]) /* Not IPv4. */
        return true;
    return size >= 34 && (!memcmp(frame + 26, host, 4) || !memcmp(frame + 26, none, 4));
}

static unsigned usb_receive(void *context, const uint8_t **frame)
{
    s3_net_t *net = context;
    unsigned size;
    while ((size = ncm_receive(frame)))
        if (from_host(net, *frame, size))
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
    if (p->address != PORTAL_MDNS_GROUP && !ip_near(carrier(net), p->address))
        return;
    int result = ip_udp_send(stack(net), &net->mdns, p->address, p->port, p->data, p->size);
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
    if (ip_near(carrier(net), d->source) && d->source_port &&
        (d->destination == PORTAL_MDNS_GROUP || d->destination == net_address(net)) &&
        portal_mdns_receive(&net->dns, d->data, d->size, d->source, d->source_port, &answer))
        announce(net, &answer);
}

static bool hear(s3_net_t *net)
{
    for (unsigned i = 0; i < CLIENTS; ++i) {
        client_t *c = &net->clients[i];
        ip_tcp_init(&c->tcp, c->rx, sizeof c->rx, c->tx, sizeof c->tx);
        net->pool[i] = &c->tcp;
    }
    return ip_udp_open(stack(net), &net->mdns, carrier(net), PORTAL_MDNS_PORT, mdns_input, net) == IP_OK &&
           ip_tcp_listen(stack(net), &net->web, carrier(net), 80, net->pool, CLIENTS) == IP_OK;
}

void net_start(s3_net_t *net, const uint8_t seed[32])
{
    ip_init(&net->ip, seed, 0);
    net->link = (ip_link_t){.ops = &usb_ops, .context = net, .private = true,
                            .group = PORTAL_MDNS_GROUP};
    memcpy(net->link.mac, net->mac, 6);
    ip_attach(&net->ip, &net->link);
    ip_udp_open(&net->ip, &net->dhcp, &net->link, 67, dhcp_server, net);
    hear(net);
}

void net_begin(s3_net_t *net, uint32_t now)
{
    net->link.up = true;
    ip_configure(&net->ip, &net->link, USB_ADDRESS, 0xfffffffc, 0);
    ip_arp_add(&net->ip, &net->link, USB_PEER, net->peer);
    portal_mdns_begin(&net->dns, "sumi", USB_ADDRESS);
    net->last_dns = now;
}

bool net_air(s3_net_t *net, ip_link_t *link, uint32_t now)
{
    net->air.link = link;
    net->air.address = link->address;
    net->air.asked = net->now = net->last_dns = now;
    if (!hear(net))
        return false;
    net->web.near = true;
    link->group = PORTAL_MDNS_GROUP;
    portal_mdns_begin(&net->dns, "sumi", link->address);
    return true;
}

void net_air_moved(s3_net_t *net)
{
    net->air.address = net->air.link->address;
    portal_mdns_moved(&net->dns, net->air.address);
}

/* A place for the next frame. */
static bool free_buffer(s3_net_t *net)
{
    const ip_link_t *link = carrier(net);
    return link->ops->buffer(link->context);
}

/* Cut a connection off. The one reset has to leave: a browser that gets
 * none waits for the rest of its answer for ever. */
static void cut(s3_net_t *net, client_t *c)
{
    c->cut = !free_buffer(net);
    if (!c->cut)
        ip_tcp_abort(stack(net), &c->tcp);
}

/* A browser opens connections it may never use. They end with a FIN, so
 * that none is taken for a request later, and need no more once that has
 * arrived. While every place is taken they go early, or a request would
 * wait a second for its next SYN. */
static bool silent(s3_net_t *net, client_t *c)
{
    http_t *h = &c->http;
    if (h->state != HTTP_HEAD || h->used)
        return false;
    if (c->closing) {
        if (c->tcp.state == IP_TCP_FIN_WAIT_2)
            cut(net, c);
        return true;
    }
    if (net->now - h->began < (net->full ? SILENT : HEADS))
        return false;
    ip_tcp_close(&c->tcp);
    h->until = net->now + QUIET;
    return c->closing = true;
}

/* True when there was work: at most the segment that has arrived, and what
 * then fits in the send buffer. */
static bool serve(s3_net_t *net, client_t *c)
{
    ip_tcp_t *t = &c->tcp;
    http_t *h = &c->http;
    if (t->state == IP_TCP_FREE || t->state == IP_TCP_SYN_RECEIVED)
        return false;
    /* The browser has the whole answer. When nothing more comes from it, its
     * place is free, however late it closes. */
    if (c->closing && http_over(h))
        ip_tcp_leave(stack(net), t);
    if (t->state == IP_TCP_CLOSED) {
        http_end(net, h);
        c->open = c->closing = c->cut = false;
        ip_tcp_release(t);
        return false;
    }
    if (!c->open) {
        http_begin(net, h);
        c->open = true;
    }
    /* Nothing is in tx before the answer, so the request is read there. */
    const uint8_t *data;
    size_t size;
    unsigned took;
    int state = h->state;
    if (net->wifi)
        net->air.from = t->remote;
    bool worked = state == HTTP_LIST || state == HTTP_SEEK || state == HTTP_SHOP;
    do {
        size = ip_tcp_peek(t, &data);
        took = http_input(net, h, data, size, c->tx);
        ip_tcp_consume(t, took);
        worked |= took;
    } while (size && took);
    worked |= (int)h->state != state;
    if (net->failed || silent(net, c))
        return worked;
    /* A client may half-close after its request, not before. */
    bool early = (ip_tcp_events(t) & IP_TCP_EOF) && !c->closing &&
                 (h->state == HTTP_HEAD || h->state == HTTP_BODY || h->state == HTTP_WATCH);
    if (c->cut || early || (int32_t)(net->now - h->until) >= 0) {
        cut(net, c);
        return worked;
    }
    if (h->state == HTTP_WATCH && !c->closing)
        worked |= watch_step(net, c);
    while (h->state == HTTP_REPLY && !c->closing) {
        uint8_t *space;
        size_t room = ip_tcp_space(t, &space);
        if (http_done(h)) {
            /* What still arrives is dropped, so a refused upload gets its
             * answer and no reset. */
            ip_tcp_close(t);
            c->closing = true;
        } else if (room) {
            int count = http_output(net, h, space, room);
            if (count < 0) {
                cut(net, c);
                return true;
            }
            ip_tcp_commit(t, count);
            worked = true;
        } else {
            break;
        }
    }
    return worked;
}

/* Nobody waits for anything. Who watches the screen may do so for hours. */
static bool idle(const s3_net_t *net)
{
    for (unsigned i = 0; i < CLIENTS; ++i)
        if (net->clients[i].tcp.state != IP_TCP_FREE && net->clients[i].http.state != HTTP_WATCH)
            return false;
    return true;
}

/* USB moves one packet of 64 bytes in each step, so one step a millisecond
 * is 64 KB/s, and Wi-Fi moves a few frames. While something moves the next step is due at once. After
 * BURST it is due with the next millisecond, for a processor that rests. */
static void pace(s3_net_t *net, bool worked)
{
    const ip_stats_t *air = &stack(net)->stats;
    uint32_t packets = net->wifi ? air->received + air->sent : ncm_packets();
    if (worked || packets != net->packets)
        net->active = net->now;
    net->packets = packets;
    if (!net->eager)
        net->burst = net->now;
    net->eager = net->now - net->active < LINGER && net->now - net->burst < BURST;
}

void net_step(s3_net_t *net, uint32_t now)
{
    net->now = now;
    http_tick(net);
    ip_input(stack(net), now);
    net->full = true;
    for (unsigned i = 0; i < CLIENTS; ++i)
        net->full &= net->clients[i].tcp.state != IP_TCP_FREE;
    /* The work of one connection in each step, in turns. The keyboard and
     * the sound wait for no more than that. */
    bool worked = false;
    for (unsigned i = 0; i < CLIENTS && !worked && !net->failed; ++i) {
        worked = serve(net, &net->clients[net->turn]);
        net->turn = (net->turn + 1) % CLIENTS;
    }
    pace(net, worked);
    if (net->failed)
        return;
    if (net->counting && idle(net)) {
        uint32_t free, total;
        net->counting = !volume_space(&free, &total) && os_error() == OS_OK;
    }
    ip_output(stack(net), now);
    if (net->queued) {
        announce(net, &net->pending);
        if (net->queued && net->pending.address == PORTAL_MDNS_GROUP)
            return; /* An answer to a host that ARP does not find waits for nobody. */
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
        http_end(net, &net->clients[i].http);
    shop_stop(&net->send, "stopped");
    if (!net->wifi) {
        ip_clear(&net->ip);
        return;
    }
    if (!net->air.link) /* Still waiting for the network. */
        return;
    /* The stack goes on without the Portal, so nothing of it may stay there.
     * With the link gone, or no room for a frame, nobody is told. */
    portal_mdns_packet_t bye;
    if (AIR_LINK == net->air.link && !net->failed && portal_mdns_goodbye(&net->dns, &bye))
        announce(net, &bye);
    ip_tcp_unlisten(stack(net), &net->web);
    for (unsigned i = 0; i < CLIENTS; ++i)
        ip_tcp_abort(stack(net), &net->clients[i].tcp);
    ip_udp_close(stack(net), &net->mdns);
    net->air.link->group = 0;
}
