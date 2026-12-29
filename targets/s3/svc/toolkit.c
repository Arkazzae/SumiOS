/* Toolkit's service (toolkit.h). Everything it keeps is in the lease of its
 * job: the two sockets as well, which the stack holds in a list. So every
 * way out of a function here closes what it opened, also after a cancel,
 * and room.c does it for a worker that broke. */
#include "toolkit.h"
#include <stdio.h>
#include <string.h>
#include "net.h"
#include "transport.h"
#include "../fiber.h"
#include "../../../components/portal/src/utf8.h"
#include "sumios/connect.h"
#include "system/settings.h"
#ifdef S3_WIFI
#include "../wifi/system.h"
#endif

/* In jobs.c. direct.h has it too, with much that is not needed here. */
int network_ready(void);

enum {
    JOB_TIME = 60000,
    PAUSE = 50,        /* ms before anything is sent, so that asking and cancelling floods nobody */
    TURN = 5,          /* ms between two looks at something that has no event */
    ECHO_TIME = 2000,  /* for the neighbour request and the reply */
    PORT_TIME = 1000,
    WAKE_TIME = 1000,  /* for a busy link */
    JOIN_TIME = 1000,  /* the manager takes a moment to notice its address */
    SEARCH_TIME = 20000,
    HOP_TIME = 1000,   /* for one hop of a trace to answer */
    SWEEP_WAIT = 100,  /* for a neighbour to answer the ARP of a sweep */
    LINES = 32,        /* of a search */
    CHANNELS = 14,
    ECHO_BYTES = 32,
    PORTS_MOST = 32,   /* ports of one range */
    HOPS_MOST = 20,    /* hops of one trace */
    SWEEP_MOST = 255,  /* hosts of one sweep: a /24 or narrower subnet */
    DISCARD = 9,       /* the port of a magic packet */
    MAGIC = 6 + 16 * 6,
};

typedef enum { INFO, SCAN, PING, PORTS, WAKE, LOOKUP, SWEEP, TRACE, RESOLVE, SIGNAL, ACTIONS } action_t;

/* What was asked, read from the input. */
typedef struct {
    action_t action;
    bool named; /* A name in place of the address. */
    uint32_t address;
    uint16_t port, last; /* A range of ports, last == port for one. */
    uint8_t mac[6];
} asked_t;

typedef struct {
    job_t job;
    asked_t asked;
    size_t limit, used;
    ip_udp_t socket;
    dns_query_t query;
    int handle;
    uint32_t target, begun, sent, hop;
    uint16_t identifier, sequence;
    uint16_t took; /* ms */
    bool waiting, answered, full, hopped, arrived;
    char name[DNS_NAME + 2];
    char out[];
} toolkit_t;

/* ---- The input ------------------------------------------------------------ */

/* A whole number as a program writes it, without zeros in front. */
static bool number(const char **at, const char *end, unsigned most, unsigned *out)
{
    const char *p = *at;
    unsigned n = 0;
    for (; p < end && *p >= '0' && *p <= '9'; ++p) {
        if ((p > *at && !n) || (n = n * 10 + (unsigned)(*p - '0')) > most)
            return false;
    }
    bool any = p > *at;
    *at = p;
    *out = n;
    return any;
}

static bool dotted(const char **at, const char *end, uint32_t *out)
{
    *out = 0;
    for (unsigned part = 0, n; part < 4; ++part) {
        if ((part && (*at == end || *(*at)++ != '.')) || !number(at, end, 255, &n))
            return false;
        *out = *out << 8 | n;
    }
    return true;
}

static int digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
           c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static bool mac_from(const char *text, size_t length, uint8_t mac[6])
{
    if (length != 17)
        return false;
    for (unsigned i = 0; i < 6; ++i, text += 3) {
        int high = digit(text[0]), low = digit(text[1]);
        if (high < 0 || low < 0 || (i < 5 && text[2] != ':'))
            return false;
        mac[i] = (uint8_t)(high << 4 | low);
    }
    return true;
}

/* The address of one device: not a group's, and not empty. */
static bool single(const uint8_t mac[6])
{
    static const uint8_t none[6];
    return !(mac[0] & 1) && memcmp(mac, none, 6);
}

static int understand(const char *action, const char *text, size_t length, asked_t *q)
{
    static const char words[ACTIONS][7] = {"info",  "scan",   "ping",  "ports", "wake",
                                            "lookup", "sweep", "trace", "dns",   "signal"};
    const char *at = text, *end = text + length;
    unsigned port = 0, last = 0;
    *q = (asked_t){0};
    while (q->action < ACTIONS && strcmp(action, words[q->action]))
        ++q->action;
    switch (q->action) {
    case INFO:
    case SIGNAL:
    case SCAN:
    case SWEEP:
        return length ? OS_TOO_LARGE : 0;
    case RESOLVE:
    case PING:
    case TRACE:
        if (q->action != RESOLVE && length && dotted(&at, end, &q->address) && at == end)
            return 0;
        /* An address with a mistake in it is no name. */
        for (at = text; at < end && (*at == '.' || (*at >= '0' && *at <= '9')); ++at)
            ;
        q->named = true;
        return at == end || length > DNS_NAME + 1 ? OS_TOO_LARGE : 0;
    case LOOKUP:
        return length && dotted(&at, end, &q->address) && at == end ? 0 : OS_TOO_LARGE;
    case PORTS:
        if (!length || !dotted(&at, end, &q->address) || at == end || *at++ != '\t' ||
            !number(&at, end, 65535, &port) || !port)
            return OS_TOO_LARGE;
        last = port;
        if (at != end && (*at++ != '\t' || !number(&at, end, 65535, &last)))
            return OS_TOO_LARGE;
        if (at != end || last < port || last - port + 1 > PORTS_MOST)
            return OS_TOO_LARGE;
        q->port = (uint16_t)port;
        q->last = (uint16_t)last;
        return 0;
    case WAKE:
        if (!length || !mac_from(text, length, q->mac))
            return OS_TOO_LARGE;
        return single(q->mac) ? 0 : OS_DENIED;
    default:
        return OS_DENIED;
    }
}

/* ---- The answer ----------------------------------------------------------- */

/* An answer that does not fit is never cut: result() refuses all of it. */
static void add(toolkit_t *t, const char *text, size_t size)
{
    if (t->full || size > t->limit - t->used) {
        t->full = true;
        return;
    }
    memcpy(t->out + t->used, text, size);
    t->used += size;
}

static int result(const toolkit_t *t)
{
    return t->full ? OS_TOO_LARGE : (int)t->used;
}

static int word(toolkit_t *t, const char *text)
{
    add(t, text, strlen(text));
    return result(t);
}

static void add_address(toolkit_t *t, const char *key, uint32_t a, char end)
{
    char line[32];
    int n = snprintf(line, sizeof line, "%s%u.%u.%u.%u%c", key, (unsigned)(a >> 24),
                     (unsigned)(a >> 16 & 255), (unsigned)(a >> 8 & 255), (unsigned)(a & 255), end);
    add(t, line, (size_t)n);
}

/* ---- Wi-Fi ---------------------------------------------------------------- */

#ifdef S3_WIFI
static const char securities[][6] = {
    [S3_WIFI_OPEN] = "open", [S3_WIFI_WEP] = "wep",   [S3_WIFI_WPA] = "wpa",
    [S3_WIFI_WPA2] = "wpa2", [S3_WIFI_WPA3] = "wpa3", [S3_WIFI_OTHER] = "other",
};

/* A name may be any bytes. Broken UTF-8 goes, and a control character, of
 * one byte or two, becomes a space. It never gets longer. */
static void add_name(toolkit_t *t, const link_name_t *name)
{
    char clean[LINK_NAME_MAX];
    size_t used = 0;
    for (size_t i = 0, bad = 1; i < name->len;) {
        uint32_t code;
        size_t size = utf8_next((const uint8_t *)name->bytes + i, name->len - i, &code, &bad);
        if (size && (code < 0x20 || (code >= 0x7f && code < 0xa0))) {
            clean[used++] = ' ';
        } else {
            memcpy(clean + used, name->bytes + i, size);
            used += size;
        }
        i += size ? size : bad;
    }
    add(t, clean, used);
    add(t, "\n", 1);
}

static bool joined(void *net)
{
    return s3_wifi_joined(net);
}

static int info(toolkit_t *t)
{
    s3_wifi_net_t net;
    const dhcp_t *lease = svc_net_lease();
    if (!joined(&net))
        s3_fiber_park(joined, &net, JOIN_TIME);
    const ip_link_t *link = svc_net_link();
    if (!joined(&net) || !svc_net_online())
        return OS_OFFLINE;
    char line[48];
    add(t, "name\t", 5);
    add_name(t, &net.name);
    int n = snprintf(line, sizeof line, "rssi\t%d\nchannel\t%u\nsecurity\t%s\n", net.rssi, net.channel,
                     securities[net.security]);
    add(t, line, (size_t)n);
    add_address(t, "address\t", link->address, '\n');
    add_address(t, "mask\t", link->mask, '\n');
    add_address(t, "gateway\t", link->gateway, '\n');
    add_address(t, "dns\t", lease->dns[0] ? lease->dns[0] : lease->dns[1], '\n');
    return result(t);
}

static bool search_over(void *unused)
{
    (void)unused;
    return !s3_wifi_searching();
}

/* Two lists become one, strongest first: the names, each with its strongest
 * access point, and the channels on which something louder was heard than
 * the names of that channel. */
static int scan(toolkit_t *t)
{
    s3_wifi_net_t near, loud;
    if (!s3_fiber_park(search_over, NULL, SEARCH_TIME) || !s3_wifi_searched())
        return OS_OFFLINE;
    unsigned extra = 0;
    for (unsigned c = 1; c <= CHANNELS; ++c)
        if (s3_wifi_loudest(c, &loud)) {
            extra |= 1u << c;
            for (unsigned i = 0; s3_wifi_near(i, &near); ++i)
                if (near.channel == c && near.rssi >= loud.rssi)
                    extra &= ~(1u << c);
        }
    for (unsigned lines = 0, at = 0; lines < LINES; ++lines) {
        unsigned from = 0;
        bool named = s3_wifi_near(at, &near);
        for (unsigned c = 1; extra >> c; ++c)
            if (extra >> c & 1 && s3_wifi_loudest(c, &loud) && (!named || loud.rssi > near.rssi)) {
                near = loud;
                named = true;
                from = c;
            }
        if (!named)
            break;
        if (from)
            extra &= ~(1u << from);
        else
            ++at;
        char line[24];
        int n = snprintf(line, sizeof line, "%u\t%d\t%s\t", near.channel, near.rssi,
                         securities[near.security]);
        add(t, line, (size_t)n);
        add_name(t, &near.name);
    }
    return result(t);
}
#endif

/* ---- The network ---------------------------------------------------------- */

/* An address that the stack or the network would not take to one device. */
static bool nobody(const ip_link_t *link, uint32_t a)
{
    unsigned top = a >> 24;
    return !top || top == 127 || top >> 4 == 14 || a == UINT32_MAX ||
           (link->mask != UINT32_MAX && a == (link->address | ~link->mask));
}

static int look_up(toolkit_t *t)
{
    dns_query_t *q = &t->query;
    int e = dns_resolve(svc_net_dns(), q, t->name, s3_fiber_now());
    while (e == IP_AGAIN && s3_fiber_sleep(TURN) && svc_net_online())
        e = dns_step(q, s3_fiber_now());
    dns_cancel(q); /* Its socket is in the lease. */
    if (!svc_net_online())
        return OS_OFFLINE;
    if (e == DNS_ENXDOMAIN || e == DNS_ENODATA || e == DNS_ELOOP)
        return OS_FAILED_REQUEST;
    if (e != IP_OK)
        return OS_DENIED;
    t->target = q->address;
    return 0;
}

static int look_back(toolkit_t *t)
{
    dns_query_t *q = &t->query;
    int e = dns_reverse(svc_net_dns(), q, t->asked.address, s3_fiber_now());
    while (e == IP_AGAIN && s3_fiber_sleep(TURN) && svc_net_online())
        e = dns_step(q, s3_fiber_now());
    dns_cancel(q); /* Its socket is in the lease. */
    if (!svc_net_online())
        return OS_OFFLINE;
    if (e == IP_OK)
        return word(t, q->name);
    if (e == DNS_ENXDOMAIN || e == DNS_ENODATA)
        return word(t, "-"); /* The address is fine; it just has no name. */
    return OS_FAILED_REQUEST;
}

/* The same bytes from every device. */
static uint8_t filler(unsigned i)
{
    return (uint8_t)i;
}

/* From ip_input. Only the reply to our one request counts. */
static void replied(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)socket;
    toolkit_t *t = context;
    uint32_t now = svc_net_stack()->now;
    if (!t->waiting || t->answered || now - t->begun >= ECHO_TIME || d->source != t->target ||
        d->source_port != t->identifier || d->destination_port != t->sequence || d->size != ECHO_BYTES)
        return;
    for (unsigned i = 0; i < ECHO_BYTES; ++i)
        if (d->data[i] != filler(i))
            return;
    t->took = (uint16_t)(now - t->sent);
    t->answered = true;
}

static bool answered(void *context)
{
    return ((toolkit_t *)context)->answered || !svc_net_online();
}

static int ping(toolkit_t *t)
{
    t->target = t->asked.address;
    int e = t->asked.named ? look_up(t) : 0;
    if (e)
        return e;
    ip_stack_t *stack = svc_net_stack();
    ip_link_t *link = svc_net_link();
    bool own = t->target == link->address;
    if (!own) {
        if (nobody(link, t->target))
            return OS_DENIED;
        uint8_t data[ECHO_BYTES];
        for (unsigned i = 0; i < ECHO_BYTES; ++i)
            data[i] = filler(i);
        ip_random(stack, &t->identifier, sizeof t->identifier);
        ip_random(stack, &t->sequence, sizeof t->sequence);
        if (ip_echo_open(stack, &t->socket, link, replied, t) != IP_OK)
            return OS_IN_USE;
        t->begun = s3_fiber_now();
        /* The stack asks for the neighbour, once a second, for as long as
         * somebody has something to send to it. */
        while ((e = ip_echo_send(stack, &t->socket, t->target, t->identifier, t->sequence, data,
                                 sizeof data)) == IP_AGAIN &&
               s3_fiber_sleep(TURN) && svc_net_online() && s3_fiber_now() - t->begun < ECHO_TIME)
            ;
        if (e == IP_OK) {
            t->sent = s3_fiber_now();
            t->waiting = true;
            s3_fiber_park(answered, t, ECHO_TIME - (t->sent - t->begun));
        }
        ip_udp_close(stack, &t->socket);
        if (!t->answered && (!svc_net_online() || (e != IP_OK && e != IP_AGAIN)))
            return OS_OFFLINE;
    }
    char line[24];
    int n = 0;
    uint8_t mac[6];
    add_address(t, "", t->target, '\t');
    n = own || t->answered ? snprintf(line, sizeof line, "%u\t", t->took) : snprintf(line, sizeof line, "-\t");
    add(t, line, (size_t)n);
    link = svc_net_link();
    if (!own && link && ip_neighbour(stack, link, t->target, mac) && single(mac)) {
        n = snprintf(line, sizeof line, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3],
                     mac[4], mac[5]);
        add(t, line, (size_t)n);
    }
    return word(t, "\n");
}

static bool settled(void *context)
{
    return svc_tcp_status(((toolkit_t *)context)->handle) != 0;
}

/* A peer that hangs up at once was open as well. */
static const char *port_word(int status)
{
    return status > 0 || status == SVC_TCP_RESET ? "open" : status ? "closed" : "silent";
}

/* One connection to a port: its state, or a negative error with done set,
 * when nothing was sent and the port says nothing. */
static int probe_port(toolkit_t *t, const char *host, unsigned port, bool *done)
{
    *done = false;
    t->handle = svc_tcp_open(host, (uint16_t)port);
    int status = t->handle < 0 ? t->handle : svc_tcp_status(t->handle);
    if (status < 0) {
        svc_tcp_close(t->handle);
        *done = true;
        return status == SVC_TCP_NO_ROOM ? OS_IN_USE : OS_OFFLINE;
    }
    s3_fiber_park(settled, t, PORT_TIME);
    status = svc_tcp_status(t->handle);
    svc_tcp_close(t->handle);
    if (!svc_net_online() || status == SVC_TCP_FAILED) {
        *done = true;
        return OS_OFFLINE;
    }
    return status;
}

static int ports(toolkit_t *t)
{
    const ip_link_t *link = svc_net_link();
    uint32_t to = t->asked.address;
    if (to == link->address)
        return OS_FAILED_REQUEST;
    /* Of two links with this subnet the stack may take the other one. */
    if ((to ^ link->address) & link->mask || !(to & ~link->mask) || nobody(link, to) ||
        ip_way(svc_net_stack(), to) != link)
        return OS_DENIED;
    char host[16];
    snprintf(host, sizeof host, "%u.%u.%u.%u", (unsigned)(to >> 24), (unsigned)(to >> 16 & 255),
             (unsigned)(to >> 8 & 255), (unsigned)(to & 255));
    bool done;
    /* One port is a bare word; a range is a line each, and a range that
     * does not fit is OS_TOO_LARGE through result and never cut. */
    if (t->asked.port == t->asked.last) {
        int status = probe_port(t, host, t->asked.port, &done);
        return done ? status : word(t, port_word(status));
    }
    for (unsigned p = t->asked.port; p <= t->asked.last && !t->full; ++p) {
        int status = probe_port(t, host, p, &done);
        if (done)
            return status;
        char line[16];
        int n = snprintf(line, sizeof line, "%u\t%s\n", p, port_word(status));
        add(t, line, (size_t)n);
    }
    return result(t);
}

static void ignore(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)context, (void)socket, (void)d;
}

static int wake(toolkit_t *t)
{
    uint8_t magic[MAGIC];
    memset(magic, 255, 6);
    for (unsigned i = 6; i < MAGIC; i += 6)
        memcpy(magic + i, t->asked.mac, 6);
    ip_stack_t *stack = svc_net_stack();
    t->begun = s3_fiber_now();
    for (;;) {
        ip_link_t *link = svc_net_link();
        if (!svc_net_online())
            return OS_OFFLINE;
        int e = ip_udp_open(stack, &t->socket, link, 0, ignore, NULL);
        if (e == IP_OK) {
            e = ip_udp_send(stack, &t->socket, link->address | ~link->mask, DISCARD, magic, sizeof magic);
            ip_udp_close(stack, &t->socket);
        }
        if (e == IP_OK)
            return word(t, "sent");
        if (e != IP_AGAIN)
            return OS_OFFLINE;
        if (s3_fiber_now() - t->begun >= WAKE_TIME || !s3_fiber_sleep(PAUSE))
            return OS_IN_USE;
    }
}

/* A host is alive when its ARP resolves; a line names it and its MAC. One
 * neighbour request at a time, scoped to our own subnet, a /24 at most. */
static int sweep(toolkit_t *t)
{
    ip_stack_t *stack = svc_net_stack();
    ip_link_t *link = svc_net_link();
    uint32_t net = link->address & link->mask, span = ~link->mask;
    if (span < 2 || span > SWEEP_MOST)
        return OS_FAILED_REQUEST;
    uint8_t data[ECHO_BYTES];
    for (unsigned i = 0; i < ECHO_BYTES; ++i)
        data[i] = filler(i);
    ip_random(stack, &t->identifier, sizeof t->identifier);
    ip_random(stack, &t->sequence, sizeof t->sequence);
    if (ip_echo_open(stack, &t->socket, link, ignore, t) != IP_OK)
        return OS_IN_USE;
    bool running = true;
    for (uint32_t h = 1; h < span && running && !t->full; ++h) {
        uint32_t a = net | h;
        if (a == link->address)
            continue;
        uint8_t mac[6];
        bool found = ip_neighbour(stack, link, a, mac) && single(mac);
        for (uint32_t begun = s3_fiber_now(); !found;) {
            ip_echo_send(stack, &t->socket, a, t->identifier, t->sequence, data, sizeof data);
            found = ip_neighbour(stack, link, a, mac) && single(mac);
            if (found || s3_fiber_now() - begun >= SWEEP_WAIT)
                break;
            if (!s3_fiber_sleep(TURN)) {
                running = false;
                break;
            }
            if (!svc_net_online()) {
                ip_udp_close(stack, &t->socket);
                return OS_OFFLINE;
            }
        }
        if (found) {
            add_address(t, "", a, '\t');
            char line[20];
            int n = snprintf(line, sizeof line, "%02x:%02x:%02x:%02x:%02x:%02x\n", mac[0], mac[1],
                             mac[2], mac[3], mac[4], mac[5]);
            add(t, line, (size_t)n);
        }
    }
    ip_udp_close(stack, &t->socket);
    return svc_net_online() ? result(t) : OS_OFFLINE;
}

/* A reply to the probe with the current TTL: an echo reply (icmp 0) or an
 * unreachable from the target ends the trace; anything else is a hop. */
static void traced(void *context, ip_udp_t *socket, const ip_datagram_t *d)
{
    (void)socket;
    toolkit_t *t = context;
    if (t->hopped || d->source_port != t->identifier || d->destination_port != t->sequence)
        return;
    t->hop = d->source;
    t->hopped = true;
    if (d->source == t->target && (d->icmp == 0 || d->icmp == 3)) /* a reply, or unreachable */
        t->arrived = true;
}

static bool hopped(void *context)
{
    return ((toolkit_t *)context)->hopped || !svc_net_online();
}

static int trace(toolkit_t *t)
{
    t->target = t->asked.address;
    int e = t->asked.named ? look_up(t) : 0;
    if (e)
        return e;
    ip_stack_t *stack = svc_net_stack();
    ip_link_t *link = svc_net_link();
    if (t->target == link->address || nobody(link, t->target))
        return OS_DENIED;
    uint8_t data[ECHO_BYTES];
    for (unsigned i = 0; i < ECHO_BYTES; ++i)
        data[i] = filler(i);
    ip_random(stack, &t->identifier, sizeof t->identifier);
    if (ip_echo_open(stack, &t->socket, link, traced, t) != IP_OK)
        return OS_IN_USE;
    for (unsigned ttl = 1; ttl <= HOPS_MOST && !t->arrived && !t->full; ++ttl) {
        t->hopped = false;
        t->sequence = (uint16_t)ttl;
        t->begun = s3_fiber_now();
        while ((e = ip_echo_send_ttl(stack, &t->socket, t->target, t->identifier, t->sequence, data,
                                     sizeof data, (uint8_t)ttl)) == IP_AGAIN &&
               s3_fiber_sleep(TURN) && svc_net_online() && s3_fiber_now() - t->begun < HOP_TIME)
            ;
        if (!svc_net_online()) {
            ip_udp_close(stack, &t->socket);
            return OS_OFFLINE;
        }
        if (e == IP_OK) {
            t->sent = s3_fiber_now();
            s3_fiber_park(hopped, t, HOP_TIME - (t->sent - t->begun));
        }
        if (!svc_net_online()) {
            ip_udp_close(stack, &t->socket);
            return OS_OFFLINE;
        }
        char line[8];
        int n = snprintf(line, sizeof line, "%u\t", ttl);
        add(t, line, (size_t)n);
        if (t->hopped)
            add_address(t, "", t->hop, '\n');
        else
            add(t, "*\n", 2);
    }
    ip_udp_close(stack, &t->socket);
    return result(t);
}

/* ---- The job -------------------------------------------------------------- */

int svc_toolkit_run(job_t *job)
{
    toolkit_t *t = (toolkit_t *)job;
#ifdef S3_WIFI
    if (t->asked.action == SCAN)
        return scan(t);
    /* A monitor needs to see a lost link before network_ready waits for a rejoin. */
    if (t->asked.action == SIGNAL) {
        s3_wifi_net_t net;
        if (!settings_current()->wifi || !joined(&net) || !svc_net_online())
            return OS_OFFLINE;
        char level[8];
        snprintf(level, sizeof level, "%d", net.rssi);
        return word(t, level);
    }
#endif
    if (t->asked.action != INFO && !s3_fiber_sleep(PAUSE))
        return OS_FAILED_REQUEST;
    int e = network_ready();
    if (e)
        return e;
    switch (t->asked.action) {
#ifdef S3_WIFI
    case INFO:
        return info(t);
#endif
    case PING:
        return ping(t);
    case PORTS:
        return ports(t);
    case WAKE:
        return wake(t);
    case LOOKUP:
        return look_back(t);
    case SWEEP:
        return sweep(t);
    case TRACE:
        return trace(t);
    case RESOLVE:
        e = look_up(t);
        if (e)
            return e;
        add_address(t, "", t->target, '\n');
        return result(t);
    default:
        return OS_OFFLINE;
    }
}

int svc_toolkit_start(const char *action, const char *input, size_t length, size_t limit)
{
    asked_t asked;
    int e = understand(action, input, length, &asked);
    if (e)
        return e;
    if (asked.action == SCAN) {
#ifdef S3_WIFI
        if (!settings_current()->wifi)
#endif
            return OS_OFFLINE;
    }
    job_t *job;
    e = svc_job_start(svc_toolkit_run, sizeof(toolkit_t) + limit, JOB_TIME, &job);
    if (e)
        return e == OS_TOO_LARGE ? OS_FAILED_REQUEST : e;
    toolkit_t *t = (toolkit_t *)job;
    t->asked = asked;
    t->limit = limit;
    job->answer = t->out;
    if (asked.named) {
        memcpy(t->name, input, length);
        e = dns_valid(t->name) ? 0 : OS_TOO_LARGE;
    }
#ifdef S3_WIFI
    /* Here, as a search cannot be asked for on a fiber. The job is there
     * first, so nobody searches for an app that was refused. */
    link_request_t request = {.ask = LINK_SCAN};
    if (asked.action == SCAN && !s3_wifi_system_ask(&request))
        e = OS_OFFLINE;
#endif
    if (e) {
        svc_job_finish();
        return e;
    }
    return OS_PENDING;
}
