/* Ethernet II, ARP (RFC 826), IPv4 (RFC 791, RFC 1122), ICMP echo
 * (RFC 792) and UDP (RFC 768). No forwarding between links, no
 * fragment reassembly and no IP options on output. */
#include "internal.h"
#include "../boot/loader/sha256.h"

enum { ARP_FREE, ARP_PENDING, ARP_READY, ARP_STATIC };
enum { ECHO_REPLY = 0, ECHO_REQUEST = 8, UNREACHABLE = 3, TIME_EXCEEDED = 11 };
enum { ARP_LIFE = 300000, ARP_RETRY = 1000, ARP_ASKED = 3000 };

static const uint8_t broadcast[6] = {255, 255, 255, 255, 255, 255};

uint32_t ip_sum(const uint8_t *p, size_t size, uint32_t sum)
{
    for (; size >= 2; p += 2, size -= 2)
        sum += be16(p);
    if (size)
        sum += *p << 8;
    while (sum >> 16)
        sum = (sum & 65535) + (sum >> 16);
    return sum;
}

uint32_t ip_pseudo(uint32_t source, uint32_t destination, unsigned protocol, unsigned size)
{
    return (source >> 16) + (source & 65535) + (destination >> 16) + (destination & 65535) +
           protocol + size;
}

void ip_random(ip_stack_t *s, void *out, size_t size)
{
    uint8_t *p = out;
    while (size) {
        uint8_t block[32];
        s3_sha256_t h;
        s3_sha256_begin(&h);
        s3_sha256_add(&h, s->secret, sizeof s->secret);
        s3_sha256_add(&h, &s->counter, sizeof s->counter);
        s3_sha256_add(&h, "random", 6);
        s3_sha256_end(&h, block);
        ++s->counter;
        size_t n = size < sizeof block ? size : sizeof block;
        memcpy(p, block, n);
        p += n;
        size -= n;
    }
}

void ip_init(ip_stack_t *s, const uint8_t seed[32], uint32_t now)
{
    memset(s, 0, sizeof *s);
    memcpy(s->secret, seed, sizeof s->secret);
    s->now = now;
    ip_random(s, &s->ident, sizeof s->ident);
}

void ip_clear(ip_stack_t *s)
{
    tcp_clear(s);
    memset(s, 0, sizeof *s);
}

bool ip_attach(ip_stack_t *s, ip_link_t *link)
{
    for (unsigned i = 0; i < IP_LINKS; ++i) {
        if (!s->links[i]) {
            s->links[i] = link;
            return true;
        }
    }
    return false;
}

void ip_detach(ip_stack_t *s, ip_link_t *link)
{
    unsigned index = ip_index(s, link);
    if (index == IP_LINKS)
        return;
    ip_configure(s, link, 0, 0, 0);
    for (unsigned i = 0; i < IP_ARP; ++i)
        if (s->arp[i].link == index && s->arp[i].state != ARP_FREE)
            memset(&s->arp[i], 0, sizeof s->arp[i]);
    s->links[index] = NULL;
}

unsigned ip_index(const ip_stack_t *s, const ip_link_t *link)
{
    for (unsigned i = 0; i < IP_LINKS; ++i)
        if (s->links[i] == link)
            return i;
    return IP_LINKS;
}

static void arp_forget(ip_stack_t *s, unsigned link)
{
    for (unsigned i = 0; i < IP_ARP; ++i)
        if (s->arp[i].link == link && s->arp[i].state != ARP_STATIC)
            memset(&s->arp[i], 0, sizeof s->arp[i]);
}

void ip_configure(ip_stack_t *s, ip_link_t *link, uint32_t address, uint32_t mask, uint32_t gateway)
{
    uint32_t old = link->address;
    if (old && old != address)
        tcp_moved(s, link, old);
    if (old != address || link->mask != mask || link->gateway != gateway)
        arp_forget(s, ip_index(s, link));
    link->address = address;
    link->mask = address ? mask : 0;
    link->gateway = address ? gateway : 0;
}

static bool on_link(const ip_link_t *l, uint32_t address)
{
    if (l->tunnel)
        return l->address && ((address ^ l->gateway) & l->mask) == 0;
    return l->address && ((address ^ l->address) & l->mask) == 0;
}

static bool directed(const ip_link_t *l, uint32_t address)
{
    return !l->tunnel && l->address && l->mask != IP_BROADCAST && address == (l->address | ~l->mask);
}

bool ip_near(const ip_link_t *link, uint32_t address)
{
    return address != link->address && (address & ~link->mask) && on_link(link, address) &&
           !directed(link, address);
}

static unsigned mtu(const ip_link_t *l)
{
    return l->mtu ? l->mtu : IP_MTU;
}

static bool multicast(uint32_t address)
{
    return (address >> 28) == 14;
}

/* Never a route to or from these. */
static bool martian(uint32_t address)
{
    return multicast(address) || address == IP_BROADCAST || (address >> 24) == 127 ||
           (address >> 24) == 0;
}

static ip_arp_t *arp_find(ip_stack_t *s, unsigned link, uint32_t address)
{
    for (unsigned i = 0; i < IP_ARP; ++i) {
        ip_arp_t *a = &s->arp[i];
        if (a->state != ARP_FREE && a->link == link && a->address == address)
            return a;
    }
    return NULL;
}

static ip_arp_t *arp_slot(ip_stack_t *s)
{
    ip_arp_t *best = NULL;
    for (unsigned i = 0; i < IP_ARP; ++i) {
        ip_arp_t *a = &s->arp[i];
        if (a->state == ARP_FREE)
            return a;
        if (a->state == ARP_STATIC)
            continue;
        if (!best) {
            best = a;
            continue;
        }
        /* Prefer the oldest pending request, then the soonest expiry. */
        if ((a->state == ARP_PENDING) != (best->state == ARP_PENDING)) {
            if (a->state == ARP_PENDING)
                best = a;
        } else if (before(a->expires, best->expires)) {
            best = a;
        }
    }
    if (best)
        memset(best, 0, sizeof *best);
    return best;
}

bool ip_arp_add(ip_stack_t *s, ip_link_t *link, uint32_t address, const uint8_t mac[6])
{
    unsigned index = ip_index(s, link);
    ip_arp_t *a = arp_find(s, index, address);
    if (!a)
        a = arp_slot(s);
    if (index == IP_LINKS || !a)
        return false;
    *a = (ip_arp_t){.address = address, .link = index, .state = ARP_STATIC};
    memcpy(a->mac, mac, 6);
    return true;
}

bool ip_neighbour(ip_stack_t *s, const ip_link_t *link, uint32_t address, uint8_t mac[6])
{
    const ip_arp_t *a = on_link(link, address) ? arp_find(s, ip_index(s, link), address) : NULL;
    if (!a || a->state < ARP_READY)
        return false;
    memcpy(mac, a->mac, 6);
    return true;
}

static uint8_t *raw(ip_link_t *link, const uint8_t to[6], unsigned type)
{
    if (!link->up)
        return NULL;
    uint8_t *f = link->ops->buffer(link->context);
    if (!f)
        return NULL;
    memcpy(f, to, 6);
    memcpy(f + 6, link->mac, 6);
    put16(f + 12, type);
    return f;
}

static bool submit(ip_stack_t *s, ip_link_t *link, uint8_t *frame, unsigned size)
{
    if (size < 60) {
        memset(frame + size, 0, 60 - size);
        size = 60;
    }
    if (!link->ops->submit(link->context, size))
        return false;
    ++s->stats.sent;
    return true;
}

static bool arp_send(ip_stack_t *s, ip_link_t *link, unsigned op, const uint8_t to[6],
                     uint32_t target)
{
    uint8_t *f = raw(link, op == 1 ? broadcast : to, ETH_ARP);
    if (!f)
        return false;
    uint8_t *a = f + 14;
    memcpy(a, "\0\1\10\0\6\4\0", 7);
    a[7] = op;
    memcpy(a + 8, link->mac, 6);
    put32(a + 14, link->address);
    memcpy(a + 18, op == 1 ? (const uint8_t *)"\0\0\0\0\0\0" : to, 6);
    put32(a + 24, target);
    return submit(s, link, f, 42);
}

static void arp_input(ip_stack_t *s, ip_link_t *link, const uint8_t *p, unsigned size)
{
    if (size < 28 || memcmp(p, "\0\1\10\0\6\4\0", 7) || (p[7] != 1 && p[7] != 2))
        return;
    uint32_t sender = be32(p + 14), target = be32(p + 24);
    if ((p[8] & 1) || (sender && martian(sender)))
        return;
    if (sender && (sender == link->address || (link->private && !on_link(link, sender))))
        return;
    unsigned index = ip_index(s, link);
    bool ours = link->address && target == link->address;
    if (sender) {
        ip_arp_t *a = arp_find(s, index, sender);
        if (!a && ours && (a = arp_slot(s))) {
            a->address = sender;
            a->link = index;
        }
        if (a && a->state != ARP_STATIC) {
            memcpy(a->mac, p + 8, 6);
            a->state = ARP_READY;
            a->expires = s->now + ARP_LIFE;
        }
    }
    if (ours && p[7] == 1)
        arp_send(s, link, 2, p + 8, sender);
}

/* Resolve a next hop. Starts or repeats a request while unresolved. */
static const uint8_t *arp_lookup(ip_stack_t *s, ip_link_t *link, uint32_t hop)
{
    unsigned index = ip_index(s, link);
    ip_arp_t *a = arp_find(s, index, hop);
    if (a && a->state >= ARP_READY)
        return a->mac;
    if (!a) {
        a = arp_slot(s);
        if (!a)
            return NULL;
        a->address = hop;
        a->link = index;
        a->state = ARP_PENDING;
        a->retry = s->now;
    }
    a->expires = s->now + ARP_ASKED;
    if (due(s->now, a->retry) && arp_send(s, link, 1, NULL, hop))
        a->retry = s->now + ARP_RETRY;
    return NULL;
}

static void arp_timers(ip_stack_t *s)
{
    for (unsigned i = 0; i < IP_ARP; ++i) {
        ip_arp_t *a = &s->arp[i];
        if (a->state == ARP_FREE || a->state == ARP_STATIC)
            continue;
        if (a->link >= IP_LINKS || !s->links[a->link] || due(s->now, a->expires)) {
            memset(a, 0, sizeof *a);
        } else if (a->state == ARP_PENDING && due(s->now, a->retry) &&
                   arp_send(s, s->links[a->link], 1, NULL, a->address)) {
            a->retry = s->now + ARP_RETRY;
        }
    }
}

/* A link given by the caller is the only one tried. */
static bool route(ip_stack_t *s, ip_link_t **link, uint32_t destination, uint32_t *hop)
{
    *hop = destination;
    if (destination == IP_BROADCAST || multicast(destination))
        return *link && (*link)->up && !(*link)->tunnel;
    for (unsigned i = 0; i < IP_LINKS; ++i) {
        ip_link_t *l = s->links[i];
        if (l && l->up && (!*link || *link == l) &&
            (on_link(l, destination) || directed(l, destination))) {
            *link = l;
            return true;
        }
    }
    if (martian(destination))
        return false;
    for (unsigned i = 0; i < IP_LINKS; ++i) {
        ip_link_t *l = s->links[i];
        if (l && l->up && (!*link || *link == l) && !l->private && !l->tunnel && l->gateway &&
            on_link(l, l->gateway)) {
            *link = l;
            *hop = l->gateway;
            return true;
        }
    }
    return false;
}

ip_link_t *ip_way(ip_stack_t *s, uint32_t address)
{
    ip_link_t *link = NULL;
    uint32_t hop;
    return route(s, &link, address, &hop) ? link : NULL;
}

uint8_t *ip_frame(ip_stack_t *s, ip_link_t **link, uint32_t destination, int *error)
{
    uint32_t hop;
    if (!route(s, link, destination, &hop)) {
        *error = IP_EUNREACH;
        return NULL;
    }
    ip_link_t *l = *link;
    uint8_t mac[6];
    if (l->tunnel) {
        memcpy(mac, l->mac, 6);
    } else if (hop == IP_BROADCAST || directed(l, hop)) {
        memcpy(mac, broadcast, 6);
    } else if (multicast(hop)) {
        memcpy(mac, "\1\0\x5e", 3);
        mac[3] = hop >> 16 & 0x7f;
        mac[4] = hop >> 8;
        mac[5] = hop;
    } else {
        const uint8_t *known = arp_lookup(s, l, hop);
        if (!known) {
            *error = IP_AGAIN;
            return NULL;
        }
        memcpy(mac, known, 6);
    }
    uint8_t *f = raw(l, mac, ETH_IP);
    if (!f)
        *error = IP_AGAIN;
    return f;
}

bool ip_send(ip_stack_t *s, ip_link_t *link, uint8_t *frame, uint32_t source,
             uint32_t destination, unsigned protocol, unsigned size, uint8_t ttl)
{
    uint8_t *p = frame + 14, *payload = frame + HEADERS;
    p[0] = 0x45;
    p[1] = 0;
    put16(p + 2, size + 20);
    put16(p + 4, s->ident++);
    put16(p + 6, 0x4000); /* Never fragmented. */
    /* A caller's own TTL, else the default: RFC 6762 asks 255 on
     * link-local multicast, 64 otherwise. */
    p[8] = ttl ? ttl : (destination >> 8) == 0xe00000 ? 255 : 64;
    p[9] = protocol;
    put16(p + 10, 0);
    put32(p + 12, source);
    put32(p + 16, destination);
    put16(p + 10, ~ip_sum(p, 20, 0));
    if (protocol == PROTO_UDP || protocol == PROTO_TCP) {
        unsigned at = protocol == PROTO_UDP ? 6 : 16;
        put16(payload + at, 0);
        unsigned sum = ~ip_sum(payload, size, ip_pseudo(source, destination, protocol, size)) & 65535;
        put16(payload + at, !sum && protocol == PROTO_UDP ? 65535 : sum);
    }
    return submit(s, link, frame, size + HEADERS);
}

/* An echo request or reply. */
static int echo_send(ip_stack_t *s, ip_link_t *link, uint32_t to, unsigned type, unsigned identifier,
                     unsigned sequence, const uint8_t *data, unsigned size, uint8_t ttl)
{
    int error;
    uint8_t *f = ip_frame(s, &link, to, &error);
    if (!f)
        return error;
    uint8_t *p = f + HEADERS;
    p[0] = type;
    p[1] = 0;
    put16(p + 2, 0);
    put16(p + 4, identifier);
    put16(p + 6, sequence);
    memcpy(p + 8, data, size);
    put16(p + 2, ~ip_sum(p, size + 8, 0));
    return ip_send(s, link, f, link->address, to, PROTO_ICMP, size + 8, ttl) ? IP_OK : IP_AGAIN;
}

static void icmp_input(ip_stack_t *s, ip_link_t *link, uint32_t source, const uint8_t *p, unsigned size)
{
    unsigned type = size >= 8 ? p[0] : 0;
    bool echo = type == ECHO_REQUEST || type == ECHO_REPLY;
    bool error = type == TIME_EXCEEDED || type == UNREACHABLE;
    if (size < 8 || (!echo && !error) || (echo && p[1]))
        return;
    if (ip_sum(p, size, 0) != 65535) {
        ++s->stats.checksum;
        return;
    }
    if (type == ECHO_REQUEST) {
        echo_send(s, link, source, ECHO_REPLY, be16(p + 4), be16(p + 6), p + 8, size - 8, 0);
        return;
    }
    uint16_t identifier = be16(p + 4), sequence = be16(p + 6);
    if (error) {
        /* The report starts with the datagram it concerns: an IPv4 header
         * and the first bytes of the echo we sent. Match it to ours. */
        const uint8_t *q = p + 8;
        unsigned left = size - 8, header = left >= 20 ? (q[0] & 15) * 4 : 0;
        if (header < 20 || left < header + 8 || q[9] != PROTO_ICMP || q[header] != ECHO_REQUEST)
            return;
        identifier = be16(q + header + 4);
        sequence = be16(q + header + 6);
    }
    for (ip_udp_t *u = s->udp; u; u = u->next) {
        if (u->port || u->link != link)
            continue;
        ip_datagram_t d = {link, source, link->address, identifier, sequence,
                           error ? NULL : p + 8, error ? 0 : size - 8, (uint8_t)type};
        u->receive(u->context, u, &d);
        return;
    }
}

static void udp_input(ip_stack_t *s, ip_link_t *link, uint32_t source, uint32_t destination,
                      const uint8_t *p, unsigned size, bool group)
{
    if (size < 8)
        return;
    unsigned length = be16(p + 4);
    if (length < 8 || length > size) {
        ++s->stats.dropped;
        return;
    }
    if (be16(p + 6) && ip_sum(p, length, ip_pseudo(source, destination, PROTO_UDP, length)) != 65535) {
        ++s->stats.checksum;
        return;
    }
    unsigned port = be16(p + 2);
    for (ip_udp_t *u = s->udp; u; u = u->next) {
        /* Port 0 is an echo socket. */
        if (!port || u->port != port || (u->link && u->link != link) || (group && u->link != link))
            continue;
        ip_datagram_t d = {link, source, destination, be16(p), port, p + 8, length - 8, 0};
        u->receive(u->context, u, &d);
        return;
    }
    ++s->stats.unreachable;
}

static void ipv4_input(ip_stack_t *s, ip_link_t *link, const uint8_t *p, unsigned size)
{
    if (size < 20 || (p[0] >> 4) != 4)
        return;
    unsigned header = (p[0] & 15) * 4, total = be16(p + 2);
    if (header < 20 || total < header || total > size || !p[8]) {
        ++s->stats.dropped;
        return;
    }
    if (ip_sum(p, header, 0) != 65535) {
        ++s->stats.checksum;
        return;
    }
    if (be16(p + 6) & 0x3fff) {
        ++s->stats.fragments; /* No reassembly: drop every fragment. */
        return;
    }
    uint32_t source = be32(p + 12), destination = be32(p + 16);
    unsigned protocol = p[9];
    if ((source && martian(source)) || (source && source == link->address) ||
        (!source && protocol != PROTO_UDP) ||
        (link->private && source && !on_link(link, source))) {
        ++s->stats.dropped;
        return;
    }
    bool mine = link->address && destination == link->address;
    bool group = !link->tunnel && link->group && destination == link->group;
    bool wide = !link->tunnel && (destination == IP_BROADCAST || directed(link, destination));
    /* A link without an address still takes unicast UDP, as a DHCP
     * server may send the offer straight to the offered address. */
    bool waiting = !link->tunnel && !link->address && protocol == PROTO_UDP && !multicast(destination);
    if (!mine && !group && !wide && !waiting) {
        ++s->stats.dropped;
        return;
    }
    p += header;
    size = total - header;
    if (protocol == PROTO_UDP)
        udp_input(s, link, source, destination, p, size, group);
    else if (protocol == PROTO_TCP && mine)
        tcp_input(s, link, source, destination, p, size);
    else if (protocol == PROTO_ICMP && mine)
        icmp_input(s, link, source, p, size);
}

static void ethernet(ip_stack_t *s, ip_link_t *link, const uint8_t *f, unsigned size)
{
    ++s->stats.received;
    if (size < 14 || size > IP_FRAME + 4)
        return;
    bool ours = !memcmp(f, link->mac, 6) || !memcmp(f, broadcast, 6);
    if (!ours && link->group && !memcmp(f, "\1\0\x5e", 3)) {
        uint32_t g = link->group;
        ours = f[3] == (g >> 16 & 0x7f) && f[4] == (uint8_t)(g >> 8) && f[5] == (uint8_t)g;
    }
    if (!ours || f[6] & 1)
        return;
    unsigned type = be16(f + 12);
    if (type == ETH_ARP)
        arp_input(s, link, f + 14, size - 14);
    else if (type == ETH_IP)
        ipv4_input(s, link, f + 14, size - 14);
}

void ip_deliver(ip_stack_t *s, ip_link_t *link, const uint8_t *packet, size_t size)
{
    ++s->stats.received;
    if (link->up && size <= mtu(link))
        ipv4_input(s, link, packet, (unsigned)size);
}

void ip_input(ip_stack_t *s, uint32_t now)
{
    s->now = now;
    for (unsigned i = 0; i < IP_LINKS; ++i) {
        ip_link_t *l = s->links[i];
        for (unsigned n = 0; l && l->up && !l->tunnel && n < IP_BUDGET; ++n) {
            /* Take a frame only when an answer can leave at once. */
            if (!l->ops->buffer(l->context))
                break;
            const uint8_t *frame;
            unsigned size = l->ops->receive(l->context, &frame);
            if (!size)
                break;
            ethernet(s, l, frame, size);
        }
    }
}

void ip_output(ip_stack_t *s, uint32_t now)
{
    s->now = now;
    arp_timers(s);
    tcp_output(s);
}

void ip_poll(ip_stack_t *s, uint32_t now)
{
    ip_input(s, now);
    ip_output(s, now);
}

uint32_t ip_wait(const ip_stack_t *s, uint32_t now)
{
    uint32_t wait = tcp_wait(s, now);
    for (unsigned i = 0; i < IP_ARP; ++i) {
        const ip_arp_t *a = &s->arp[i];
        if (a->state == ARP_PENDING) {
            uint32_t d = due(now, a->retry) ? 0 : a->retry - now;
            if (d < wait)
                wait = d;
        }
    }
    return wait;
}

static bool port_used(const ip_stack_t *s, uint16_t port)
{
    for (const ip_udp_t *u = s->udp; u; u = u->next)
        if (u->port == port)
            return true;
    return false;
}

int ip_udp_open(ip_stack_t *s, ip_udp_t *u, ip_link_t *link, uint16_t port, ip_udp_fn *receive,
                void *context)
{
    if (!receive)
        return IP_EINVAL;
    for (unsigned tries = 0; !port; ++tries) {
        uint16_t r;
        ip_random(s, &r, sizeof r);
        r |= 0xc000;
        if (!port_used(s, r))
            port = r;
        else if (tries > 64)
            return IP_EINUSE;
    }
    if (port_used(s, port))
        return IP_EINUSE;
    *u = (ip_udp_t){s->udp, link, receive, context, port};
    s->udp = u;
    return IP_OK;
}

void ip_udp_close(ip_stack_t *s, ip_udp_t *u)
{
    for (ip_udp_t **p = &s->udp; *p; p = &(*p)->next) {
        if (*p == u) {
            *p = u->next;
            break;
        }
    }
    memset(u, 0, sizeof *u);
}

void ip_udp_forget(ip_stack_t *s, const void *from, size_t size)
{
    for (ip_udp_t **p = &s->udp; *p;) {
        if ((uintptr_t)*p - (uintptr_t)from < size)
            *p = (*p)->next;
        else
            p = &(*p)->next;
    }
}

int ip_echo_open(ip_stack_t *s, ip_udp_t *u, ip_link_t *link, ip_udp_fn *receive, void *context)
{
    if (!receive || !link)
        return IP_EINVAL;
    for (const ip_udp_t *o = s->udp; o; o = o->next)
        if (!o->port && o->link == link)
            return IP_EINUSE;
    *u = (ip_udp_t){s->udp, link, receive, context, 0};
    s->udp = u;
    return IP_OK;
}

int ip_echo_send_ttl(ip_stack_t *s, ip_udp_t *u, uint32_t address, uint16_t identifier,
                     uint16_t sequence, const void *data, size_t size, uint8_t ttl)
{
    if (size + 28 > mtu(u->link))
        return IP_EINVAL;
    return echo_send(s, u->link, address, ECHO_REQUEST, identifier, sequence, data, size, ttl);
}

int ip_echo_send(ip_stack_t *s, ip_udp_t *u, uint32_t address, uint16_t identifier,
                 uint16_t sequence, const void *data, size_t size)
{
    return ip_echo_send_ttl(s, u, address, identifier, sequence, data, size, 0);
}

int ip_udp_send(ip_stack_t *s, ip_udp_t *u, uint32_t address, uint16_t port, const void *data,
                size_t size)
{
    if (!port || size > IP_MTU - 28)
        return IP_EINVAL;
    ip_link_t *link = u->link;
    int error;
    uint8_t *f = ip_frame(s, &link, address, &error);
    if (!f)
        return error;
    if (size + 28 > mtu(link))
        return IP_EINVAL;
    uint8_t *p = f + HEADERS;
    put16(p, u->port);
    put16(p + 2, port);
    put16(p + 4, size + 8);
    memcpy(p + 8, data, size);
    return ip_send(s, link, f, link->address, address, PROTO_UDP, size + 8, 0) ? IP_OK : IP_AGAIN;
}

uint8_t *ip_udp_space(ip_stack_t *s, ip_udp_t *u, uint32_t address, int *error)
{
    ip_link_t *link = u->link;
    uint8_t *f = ip_frame(s, &link, address, error);
    return f ? f + HEADERS + 8 : NULL;
}

int ip_udp_commit(ip_stack_t *s, ip_udp_t *u, uint32_t address, uint16_t port, size_t size)
{
    if (!port || size + 28 > IP_MTU)
        return IP_EINVAL;
    ip_link_t *link = u->link;
    int error;
    uint8_t *f = ip_frame(s, &link, address, &error);
    if (!f)
        return error;
    if (size + 28 > mtu(link))
        return IP_EINVAL;
    uint8_t *p = f + HEADERS;
    put16(p, u->port);
    put16(p + 2, port);
    put16(p + 4, size + 8);
    return ip_send(s, link, f, link->address, address, PROTO_UDP, size + 8, 0) ? IP_OK : IP_AGAIN;
}
