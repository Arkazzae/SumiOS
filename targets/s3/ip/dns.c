/* DNS stub resolver from RFC 1035, with RFC 2181 TTL rules and the
 * RFC 5452 advice on IDs and ports. A response must come from the
 * server's port 53 to our port, match the ID and echo the question. */
#include "dns.h"
#include <string.h>

enum { PORT = 53, HEADER = 12, TYPE_A = 1, TYPE_CNAME = 5, TYPE_PTR = 12, CLASS_IN = 1, JUMPS = 32 };

static unsigned get16(const uint8_t *p)
{
    return p[0] << 8 | p[1];
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)get16(p) << 16 | get16(p + 2);
}

static bool same(const char *a, const char *b)
{
    size_t n = strlen(a);
    return n == strlen(b) && !memcmp(a, b, n);
}

static char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static bool label_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_';
}

bool dns_valid(const char *name)
{
    size_t size = strlen(name);
    if (size && name[size - 1] == '.')
        --size;
    if (!size || size > DNS_NAME)
        return false;
    size_t label = 0;
    for (size_t i = 0; i <= size; ++i) {
        if (i == size || name[i] == '.') {
            if (!label || label > 63 || name[i - 1] == '-' || name[i - label] == '-')
                return false;
            label = 0;
        } else if (!label_char(name[i])) {
            return false;
        } else {
            ++label;
        }
    }
    return true;
}

static bool literal(const char *s, uint32_t *address)
{
    uint32_t a = 0;
    for (unsigned part = 0; part < 4; ++part) {
        unsigned value = 0, digits = 0;
        while (*s >= '0' && *s <= '9' && digits < 4) {
            value = value * 10 + (*s++ - '0');
            ++digits;
        }
        if (!digits || digits > 3 || value > 255)
            return false;
        a = a << 8 | value;
        if (part < 3 && *s++ != '.')
            return false;
    }
    if (*s)
        return false;
    *address = a;
    return true;
}

bool dns_name(const uint8_t *m, size_t size, size_t at, char out[DNS_NAME + 1], size_t *next)
{
    size_t length = 0, jumps = 0;
    bool jumped = false;
    for (;;) {
        if (at >= size)
            return false;
        unsigned c = m[at];
        if ((c & 0xc0) == 0xc0) {
            if (at + 1 >= size)
                return false;
            size_t to = (c & 0x3f) << 8 | m[at + 1];
            /* Only earlier bytes, which also rules out loops. */
            if (to >= at || ++jumps > JUMPS)
                return false;
            if (!jumped)
                *next = at + 2;
            jumped = true;
            at = to;
            continue;
        }
        if (c & 0xc0)
            return false;
        if (!c) {
            if (!jumped)
                *next = at + 1;
            out[length] = 0;
            return true;
        }
        if (at + 1 + c > size || length + c + (length ? 1 : 0) > DNS_NAME)
            return false;
        if (length)
            out[length++] = '.';
        for (unsigned i = 0; i < c; ++i) {
            char ch = m[at + 1 + i];
            if (ch == '.' || ch <= ' ' || ch > '~')
                return false;
            out[length++] = lower(ch);
        }
        at += 1 + c;
    }
}

void dns_init(dns_t *d, ip_stack_t *s)
{
    memset(d, 0, sizeof *d);
    d->stack = s;
}

void dns_servers(dns_t *d, uint32_t first, uint32_t second)
{
    d->servers[0] = first;
    d->servers[1] = second;
}

void dns_flush(dns_t *d)
{
    memset(d->cache, 0, sizeof d->cache);
}

static bool expired(uint32_t now, uint32_t at)
{
    return (int32_t)(now - at) >= 0;
}

static dns_entry_t *lookup(dns_t *d, const char *name, uint32_t now)
{
    for (unsigned i = 0; i < DNS_CACHE; ++i) {
        dns_entry_t *e = &d->cache[i];
        if (e->used && expired(now, e->expires))
            e->used = false;
        if (e->used && same(e->name, name))
            return e;
    }
    return NULL;
}

static void remember(dns_t *d, const char *name, uint32_t address, uint32_t ttl, uint32_t now)
{
    if (!ttl)
        return;
    dns_entry_t *e = lookup(d, name, now);
    for (unsigned i = 0; i < DNS_CACHE && !e; ++i)
        if (!d->cache[i].used)
            e = &d->cache[i];
    if (!e) {
        e = &d->cache[0];
        for (unsigned i = 1; i < DNS_CACHE; ++i)
            if ((int32_t)(d->cache[i].expires - e->expires) < 0)
                e = &d->cache[i];
    }
    memcpy(e->name, name, strlen(name) + 1);
    e->address = address;
    e->expires = now + ttl * 1000;
    e->used = true;
}

static unsigned count(const dns_t *d)
{
    return !!d->servers[0] + !!d->servers[1];
}

static uint32_t server(const dns_query_t *q)
{
    const dns_t *d = q->dns;
    unsigned n = count(d), pick;
    if (!n)
        return 0; /* They went away with the lease while the query ran. */
    pick = q->attempt % n;
    for (unsigned i = 0; i < DNS_SERVERS; ++i)
        if (d->servers[i] && !pick--)
            return d->servers[i];
    return 0;
}

static void finish(dns_query_t *q, int result)
{
    if (q->open)
        ip_udp_close(q->dns->stack, &q->socket);
    q->open = q->pending = q->next = false;
    q->result = result;
}

static bool send(dns_query_t *q)
{
    uint8_t p[HEADER + DNS_NAME + 2 + 4];
    memset(p, 0, HEADER);
    p[0] = q->id >> 8;
    p[1] = q->id;
    p[2] = 1; /* Recursion desired. */
    p[5] = 1;
    size_t at = HEADER;
    const char *s = q->target;
    while (*s) {
        size_t n = 0;
        while (s[n] && s[n] != '.')
            ++n;
        p[at++] = n;
        memcpy(p + at, s, n);
        at += n;
        s += n + (s[n] == '.');
    }
    p[at++] = 0;
    p[at++] = 0;
    p[at++] = q->reverse ? TYPE_PTR : TYPE_A;
    p[at++] = 0;
    p[at++] = CLASS_IN;
    return ip_udp_send(q->dns->stack, &q->socket, server(q), PORT, p, at) == IP_OK;
}

static void receive(void *context, ip_udp_t *socket, const ip_datagram_t *g);

static void attempt(dns_query_t *q)
{
    dns_t *d = q->dns;
    unsigned n = count(d);
    if (!n || q->attempt >= DNS_ROUNDS * n) {
        finish(q, q->failures ? DNS_EFAILED : IP_ETIMEDOUT);
        return;
    }
    if (q->open)
        ip_udp_close(d->stack, &q->socket);
    q->open = ip_udp_open(d->stack, &q->socket, NULL, 0, receive, q) == IP_OK;
    if (!q->open) {
        finish(q, IP_EINUSE);
        return;
    }
    ip_random(d->stack, &q->id, sizeof q->id);
    q->due = q->now + (1000u << (q->attempt / n));
    q->pending = !send(q);
}

/* Find a record of the answer section owned by name. */
static bool find(const uint8_t *p, size_t size, size_t at, unsigned answers, const char *name,
                 unsigned type, size_t *data, unsigned *length, uint32_t *ttl)
{
    char owner[DNS_NAME + 1];
    for (unsigned i = 0; i < answers; ++i) {
        if (!dns_name(p, size, at, owner, &at) || at + 10 > size)
            return false;
        unsigned rtype = get16(p + at), rclass = get16(p + at + 2), n = get16(p + at + 8);
        uint32_t t = get32(p + at + 4);
        at += 10;
        if (n > size - at)
            return false;
        if (rtype == type && rclass == CLASS_IN && same(owner, name)) {
            *data = at;
            *length = n;
            *ttl = t >> 31 ? 0 : t; /* RFC 2181 8 */
            return true;
        }
        at += n;
    }
    return false;
}

/* Every record must be well formed, or the whole message is ignored. */
static bool walk(const uint8_t *p, size_t size, size_t at, unsigned answers)
{
    char owner[DNS_NAME + 1];
    for (unsigned i = 0; i < answers; ++i) {
        if (!dns_name(p, size, at, owner, &at) || at + 10 > size)
            return false;
        unsigned n = get16(p + at + 8);
        at += 10;
        if (n > size - at)
            return false;
        at += n;
    }
    return true;
}

static void receive(void *context, ip_udp_t *socket, const ip_datagram_t *g)
{
    (void)socket;
    dns_query_t *q = context;
    const uint8_t *p = g->data;
    size_t size = g->size;
    if (q->result != IP_AGAIN || !g->source || g->source != server(q) || g->source_port != PORT ||
        size < HEADER || get16(p) != q->id)
        return;
    unsigned flags = get16(p + 2), answers = get16(p + 6);
    if (!(flags & 0x8000) || (flags >> 11 & 15) || get16(p + 4) != 1)
        return;
    char asked[DNS_NAME + 1];
    size_t at;
    if (!dns_name(p, size, HEADER, asked, &at) || at + 4 > size ||
        get16(p + at) != (q->reverse ? TYPE_PTR : TYPE_A) || get16(p + at + 2) != CLASS_IN ||
        !same(asked, q->target))
        return;
    at += 4;
    q->now = q->dns->stack->now;
    if (flags & 0x0200) {
        finish(q, DNS_ETRUNCATED);
        return;
    }
    unsigned code = flags & 15;
    if (code == 3) {
        finish(q, DNS_ENXDOMAIN);
        return;
    }
    if (code) {
        /* SERVFAIL, REFUSED and the rest: ask the next server. */
        ++q->failures;
        ++q->attempt;
        q->next = true;
        return;
    }
    if (!walk(p, size, at, answers))
        return;
    if (q->reverse) {
        size_t data, end;
        unsigned length;
        uint32_t ttl;
        if (find(p, size, at, answers, q->target, TYPE_PTR, &data, &length, &ttl)) {
            if (!dns_name(p, size, data, q->name, &end) || end != data + length || !*q->name)
                return;
            finish(q, IP_OK);
            return;
        }
        finish(q, DNS_ENODATA);
        return;
    }
    char current[DNS_NAME + 1];
    memcpy(current, q->target, sizeof current);
    for (;;) {
        size_t data;
        unsigned length;
        uint32_t ttl;
        if (find(p, size, at, answers, current, TYPE_A, &data, &length, &ttl) && length == 4) {
            if (ttl < q->ttl)
                q->ttl = ttl;
            q->address = get32(p + data);
            remember(q->dns, q->name, q->address, q->ttl, q->now);
            finish(q, IP_OK);
            return;
        }
        if (!find(p, size, at, answers, current, TYPE_CNAME, &data, &length, &ttl))
            break;
        char alias[DNS_NAME + 1];
        size_t end;
        if (!dns_name(p, size, data, alias, &end) || end != data + length || !*alias)
            return;
        if (++q->depth > DNS_DEPTH) {
            finish(q, DNS_ELOOP);
            return;
        }
        if (ttl < q->ttl)
            q->ttl = ttl;
        memcpy(current, alias, sizeof current);
    }
    if (same(current, q->target)) {
        finish(q, DNS_ENODATA);
        return;
    }
    /* The answer stops at an alias: ask for the alias itself. */
    memcpy(q->target, current, sizeof current);
    q->attempt = 0;
    q->failures = 0;
    q->next = true;
}

int dns_resolve(dns_t *d, dns_query_t *q, const char *name, uint32_t now)
{
    memset(q, 0, sizeof *q);
    q->dns = d;
    q->now = now;
    q->result = IP_AGAIN;
    q->ttl = DNS_TTL_MAX;
    if (literal(name, &q->address)) {
        q->result = IP_OK;
        return IP_OK;
    }
    if (!dns_valid(name)) {
        q->result = IP_EINVAL;
        return IP_EINVAL;
    }
    size_t size = strlen(name);
    if (name[size - 1] == '.')
        --size;
    for (size_t i = 0; i < size; ++i)
        q->name[i] = lower(name[i]);
    memcpy(q->target, q->name, sizeof q->target);
    dns_entry_t *e = lookup(d, q->name, now);
    if (e) {
        q->address = e->address;
        q->result = IP_OK;
        return IP_OK;
    }
    if (!count(d)) {
        q->result = IP_EUNREACH;
        return IP_EUNREACH;
    }
    attempt(q);
    return q->result;
}

/* A byte as up to three decimal digits, without zeros in front. */
static size_t decimal(char *out, unsigned v)
{
    size_t n = 0;
    if (v >= 100)
        out[n++] = '0' + v / 100;
    if (v >= 10)
        out[n++] = '0' + v / 10 % 10;
    out[n++] = '0' + v % 10;
    return n;
}

int dns_reverse(dns_t *d, dns_query_t *q, uint32_t address, uint32_t now)
{
    memset(q, 0, sizeof *q);
    q->dns = d;
    q->now = now;
    q->result = IP_AGAIN;
    q->ttl = DNS_TTL_MAX;
    q->reverse = true;
    char *t = q->target;
    for (unsigned i = 0; i < 4; ++i) {
        t += decimal(t, address >> (8 * i) & 255);
        *t++ = '.';
    }
    memcpy(t, "in-addr.arpa", sizeof "in-addr.arpa");
    if (!count(d)) {
        q->result = IP_EUNREACH;
        return IP_EUNREACH;
    }
    attempt(q);
    return q->result;
}

int dns_step(dns_query_t *q, uint32_t now)
{
    if (q->result != IP_AGAIN)
        return q->result;
    q->now = now;
    if (q->next) {
        q->next = false;
        attempt(q);
    } else if (expired(now, q->due)) {
        ++q->attempt;
        attempt(q);
    } else if (q->pending) {
        q->pending = !send(q);
    }
    return q->result;
}

void dns_cancel(dns_query_t *q)
{
    if (q->result == IP_AGAIN && q->dns)
        finish(q, IP_EABORTED);
}
