/* DHCP client (RFC 2131, options from RFC 2132). One lease on one link.
 * The lease clock counts whole seconds, so any lease length works. No
 * ARP probe and no DECLINE for an address already in use, no RELEASE
 * and no INIT-REBOOT: every start begins with DISCOVER. */
#include "dhcp.h"
#include <string.h>

enum { DISCOVER = 1, OFFER = 2, REQUEST = 3, ACK = 5, NAK = 6 };
enum {
    CLIENT = 68, SERVER = 67,
    SIZE = 300,    /* BOOTP minimum, options included. */
    FIXED = 236,   /* Up to the magic cookie. */
    REQUEST_TRIES = 4,
    RENEW_MIN = 60, /* Seconds between REQUESTs while renewing or rebinding. */
};
#define INFINITE 0xffffffffu

static const uint8_t cookie[4] = {99, 130, 83, 99};

typedef struct {
    unsigned type;
    uint32_t server, mask, router, dns[2], lease, t1, t2;
    bool has_mask, has_lease, has_t1, has_t2;
} reply_t;

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void set32(uint8_t *p, uint32_t x)
{
    p[0] = x >> 24;
    p[1] = x >> 16;
    p[2] = x >> 8;
    p[3] = x;
}

static bool usable(uint32_t a)
{
    unsigned top = a >> 24;
    return a && a != INFINITE && top != 0 && top != 127 && top < 224;
}

static bool contiguous(uint32_t mask)
{
    return mask && !(~mask & (~mask + 1));
}

/* Options in one field. Returns the overload value found, if any. */
static bool options(const uint8_t *p, size_t size, reply_t *r, unsigned *overload)
{
    for (size_t i = 0; i < size;) {
        unsigned code = p[i++];
        if (code == 0)
            continue;
        if (code == 255)
            return true;
        if (i >= size)
            return false;
        size_t len = p[i++];
        if (len > size - i)
            return false;
        const uint8_t *v = p + i;
        switch (code) {
        case 1:
            if (len == 4 && !r->has_mask) {
                r->mask = get32(v);
                r->has_mask = true;
            }
            break;
        case 3:
            if (len >= 4 && len % 4 == 0 && !r->router)
                r->router = get32(v);
            break;
        case 6:
            for (size_t j = 0; j + 4 <= len && !(r->dns[0] && r->dns[1]); j += 4) {
                uint32_t a = get32(v + j);
                if (usable(a))
                    r->dns[r->dns[0] ? 1 : 0] = a;
            }
            break;
        case 51:
            if (len == 4 && !r->has_lease) {
                r->lease = get32(v);
                r->has_lease = true;
            }
            break;
        case 52:
            if (len == 1 && overload)
                *overload = v[0];
            break;
        case 53:
            if (len == 1 && !r->type)
                r->type = v[0];
            break;
        case 54:
            if (len == 4 && !r->server)
                r->server = get32(v);
            break;
        case 58:
            if (len == 4 && !r->has_t1) {
                r->t1 = get32(v);
                r->has_t1 = true;
            }
            break;
        case 59:
            if (len == 4 && !r->has_t2) {
                r->t2 = get32(v);
                r->has_t2 = true;
            }
            break;
        }
        i += len;
    }
    /* The end option is required in the options field only. */
    return overload == NULL;
}

static bool parse(const uint8_t *p, size_t size, reply_t *r)
{
    memset(r, 0, sizeof *r);
    unsigned overload = 0;
    if (!options(p + FIXED + 4, size - FIXED - 4, r, &overload))
        return false;
    /* RFC 2132 9.3: file first, then sname. */
    if (overload > 3)
        return false;
    if ((overload & 1) && !options(p + 108, 128, r, NULL))
        return false;
    if ((overload & 2) && !options(p + 44, 64, r, NULL))
        return false;
    return r->type != 0;
}

static uint32_t jitter(dhcp_t *d, uint32_t ms)
{
    uint16_t r;
    ip_random(d->stack, &r, sizeof r);
#if S3_VENDOR_ON
    /* RFC 2131 4.1 starts at 4 s, for networks with slow servers. Here it is
     * mostly one router, and a radio that loses frames: 1, 2, 4 s and so on,
     * each a quarter more or less. */
    ms /= 4;
    return ms - ms / 4 + r % (ms / 2 + 1);
#else
    return ms - 1000 + r % 2001; /* Plus or minus one second. */
#endif
}

static bool send(dhcp_t *d)
{
    uint8_t p[SIZE];
    memset(p, 0, sizeof p);
    p[0] = 1;
    p[1] = 1;
    p[2] = 6;
    set32(p + 4, d->xid);
    uint32_t secs = (d->now - d->begun) / 1000;
    p[8] = secs > 65535 ? 255 : secs >> 8;
    p[9] = secs > 65535 ? 255 : secs;
    bool held = d->state == DHCP_RENEWING || d->state == DHCP_REBINDING;
    if (held)
        set32(p + 12, d->address);
    memcpy(p + 28, d->link->mac, 6);
    memcpy(p + FIXED, cookie, 4);
    uint8_t *o = p + FIXED + 4;
    *o++ = 53;
    *o++ = 1;
    *o++ = d->state == DHCP_SELECTING ? DISCOVER : REQUEST;
    *o++ = 61;
    *o++ = 7;
    *o++ = 1;
    memcpy(o, d->link->mac, 6);
    o += 6;
    *o++ = 57;
    *o++ = 2;
    *o++ = 576 >> 8;
    *o++ = 576 & 255;
    static const uint8_t wanted[] = {55, 7, 1, 3, 6, 51, 54, 58, 59};
    memcpy(o, wanted, sizeof wanted);
    o += sizeof wanted;
    if (d->state == DHCP_REQUESTING) {
        *o++ = 50;
        *o++ = 4;
        set32(o, d->offered);
        o += 4;
        *o++ = 54;
        *o++ = 4;
        set32(o, d->server);
        o += 4;
    }
    *o = 255;
    uint32_t to = d->state == DHCP_RENEWING ? d->server : INFINITE;
    return ip_udp_send(d->stack, &d->socket, to, SERVER, p, sizeof p) == IP_OK;
}

static void transmit(dhcp_t *d)
{
    d->pending = !send(d);
}

static void discover(dhcp_t *d)
{
    d->state = DHCP_SELECTING;
    ip_random(d->stack, &d->xid, sizeof d->xid);
    d->tries = 0;
    d->begun = d->now;
    d->due = d->now + jitter(d, 4000);
    transmit(d);
}

static void lose(dhcp_t *d)
{
    if (d->address) {
        ip_configure(d->stack, d->link, 0, 0, 0);
        d->changed = true;
    }
    d->address = d->mask = d->router = d->dns[0] = d->dns[1] = 0;
    d->server = d->offered = 0;
    discover(d);
}

/* Seconds until the next REQUEST while renewing or rebinding. */
static void again(dhcp_t *d, uint32_t until)
{
    uint32_t wait = until > d->held ? (until - d->held) / 2 : 0;
    if (wait < RENEW_MIN)
        wait = RENEW_MIN;
    d->retry = d->held + wait;
}

static void bind(dhcp_t *d, uint32_t yiaddr, const reply_t *r)
{
    uint32_t mask = r->has_mask ? r->mask : 0xffffff00u;
    uint32_t router = r->router;
    if (router && (((router ^ yiaddr) & mask) || router == yiaddr))
        router = 0; /* Never route through a host off the subnet. */
    bool fresh = yiaddr != d->address || mask != d->mask || router != d->router ||
                 r->dns[0] != d->dns[0] || r->dns[1] != d->dns[1];
    d->address = yiaddr;
    d->mask = mask;
    d->router = router;
    d->dns[0] = r->dns[0];
    d->dns[1] = r->dns[1];
    if (r->server)
        d->server = r->server;
    d->lease = r->lease;
    if (d->lease == INFINITE) {
        d->t1 = d->t2 = INFINITE;
    } else {
        uint32_t t1 = d->lease / 2, t2 = d->lease - d->lease / 8;
        if (r->has_t1 && r->has_t2 && r->t1 < r->t2 && r->t2 < d->lease && r->t1) {
            t1 = r->t1;
            t2 = r->t2;
        } else if (r->has_t2 && r->t2 > t1 && r->t2 < d->lease) {
            t2 = r->t2;
        } else if (r->has_t1 && r->t1 && r->t1 < t2) {
            t1 = r->t1;
        }
        d->t1 = t1;
        d->t2 = t2;
    }
    /* The lease began when this REQUEST went out. */
    uint32_t since = d->now - d->begun;
    d->held = since / 1000;
    d->tick = since % 1000;
    if (fresh) {
        ip_configure(d->stack, d->link, yiaddr, mask, router);
        d->changed = true;
    }
    d->state = DHCP_BOUND;
    d->pending = false;
}

static bool valid_lease(uint32_t yiaddr, const reply_t *r)
{
    uint32_t mask = r->has_mask ? r->mask : 0xffffff00u;
    if (!usable(yiaddr) || !contiguous(mask) || !r->has_lease || !r->lease)
        return false;
    /* Neither the subnet's own address nor its broadcast address. */
    if (mask < 0xfffffffeu && ((yiaddr & ~mask) == 0 || (yiaddr & ~mask) == ~mask))
        return false;
    return true;
}

static void receive(void *context, ip_udp_t *socket, const ip_datagram_t *g)
{
    (void)socket;
    dhcp_t *d = context;
    const uint8_t *p = g->data;
    if (g->source_port != SERVER || g->size < FIXED + 4 || p[0] != 2 || p[1] != 1 || p[2] != 6 ||
        get32(p + 4) != d->xid || memcmp(p + 28, d->link->mac, 6) || memcmp(p + FIXED, cookie, 4))
        return;
    reply_t r;
    if (!parse(p, g->size, &r))
        return;
    uint32_t yiaddr = get32(p + 16);
    d->now = d->stack->now;
    switch (d->state) {
    case DHCP_SELECTING:
        if (r.type != OFFER || !usable(yiaddr) || !usable(r.server))
            return;
        d->offered = yiaddr;
        d->server = r.server;
        d->state = DHCP_REQUESTING;
        d->tries = 0;
        d->begun = d->now;
        d->due = d->now + jitter(d, 4000);
        transmit(d);
        return;
    case DHCP_REQUESTING:
        if (r.server && r.server != d->server)
            return;
        if (r.type == NAK) {
            lose(d);
        } else if (r.type == ACK && yiaddr == d->offered && valid_lease(yiaddr, &r)) {
            bind(d, yiaddr, &r);
        }
        return;
    case DHCP_RENEWING: case DHCP_REBINDING:
        if (d->state == DHCP_RENEWING && r.server && r.server != d->server)
            return;
        if (r.type == NAK)
            lose(d);
        else if (r.type == ACK && valid_lease(yiaddr, &r))
            bind(d, yiaddr, &r);
        return;
    default:
        return;
    }
}

int dhcp_start(dhcp_t *d, ip_stack_t *s, ip_link_t *link, uint32_t now)
{
    memset(d, 0, sizeof *d);
    d->stack = s;
    d->link = link;
    d->now = now;
    int result = ip_udp_open(s, &d->socket, link, CLIENT, receive, d);
    if (result != IP_OK)
        return result;
    discover(d);
    return IP_OK;
}

void dhcp_step(dhcp_t *d, uint32_t now)
{
    if (d->state == DHCP_OFF)
        return;
    uint32_t elapsed = now - d->now;
    d->now = now;
    if (d->state >= DHCP_BOUND) {
        d->tick += elapsed;
        uint32_t seconds = d->tick / 1000;
        d->tick %= 1000;
        d->held = d->held + seconds < d->held ? INFINITE - 1 : d->held + seconds;
        if (d->lease != INFINITE && d->held >= d->lease) {
            lose(d); /* Expired: stop using the address. */
            return;
        }
        if (d->state == DHCP_BOUND && d->lease != INFINITE && d->held >= d->t1) {
            d->state = DHCP_RENEWING;
            ip_random(d->stack, &d->xid, sizeof d->xid);
            d->begun = now - d->tick;
            d->pending = true;
            again(d, d->t2);
        } else if (d->state == DHCP_RENEWING && d->held >= d->t2) {
            d->state = DHCP_REBINDING;
            d->begun = now;
            d->pending = true;
            again(d, d->lease);
        } else if (d->state >= DHCP_RENEWING && d->held >= d->retry) {
            d->begun = now;
            d->pending = true;
            again(d, d->state == DHCP_RENEWING ? d->t2 : d->lease);
        }
        if (d->pending)
            transmit(d);
        return;
    }
    if ((int32_t)(now - d->due) >= 0) {
        ++d->tries;
        if (d->state == DHCP_REQUESTING && d->tries >= REQUEST_TRIES) {
            discover(d);
            return;
        }
        unsigned shift = d->tries < 4 ? d->tries : 4;
        d->due = now + jitter(d, 4000u << shift);
        d->pending = true;
    }
    if (d->pending)
        transmit(d);
}

void dhcp_stop(dhcp_t *d)
{
    if (d->state == DHCP_OFF)
        return;
    ip_udp_close(d->stack, &d->socket);
    if (d->address)
        ip_configure(d->stack, d->link, 0, 0, 0);
    ip_stack_t *s = d->stack;
    ip_link_t *link = d->link;
    memset(d, 0, sizeof *d);
    d->stack = s;
    d->link = link;
}
