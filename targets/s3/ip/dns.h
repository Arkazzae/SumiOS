/* DNS stub resolver (RFC 1035) for IPv4 addresses: A records, and a PTR
 * for the reverse, over UDP. CNAME chains are followed to a bounded depth.
 * Each attempt uses a fresh random query ID and source port (RFC 5452). A truncated
 * answer fails: there is no TCP fallback. Poll dns_step after ip_input. */
#pragma once
#include "ip.h"

enum {
    DNS_NAME = 253,   /* Characters of a name without the trailing dot. */
    DNS_CACHE = 4,
    DNS_DEPTH = 8,    /* CNAMEs followed for one name. */
    DNS_SERVERS = 2,
    DNS_ROUNDS = 3,   /* Every server is tried with 1, 2 and 4 s timeouts. */
    DNS_TTL_MAX = 86400,
};

enum {
    DNS_ENXDOMAIN = -20, /* The name does not exist. */
    DNS_ENODATA = -21,   /* The name exists without an A record. */
    DNS_EFAILED = -22,   /* Every server failed or refused. */
    DNS_ETRUNCATED = -23,
    DNS_ELOOP = -24,     /* Too many CNAMEs. */
};

typedef struct {
    char name[DNS_NAME + 1];
    uint32_t address, expires;
    bool used;
} dns_entry_t;

typedef struct {
    ip_stack_t *stack;
    uint32_t servers[DNS_SERVERS];
    dns_entry_t cache[DNS_CACHE];
} dns_t;

typedef struct {
    dns_t *dns;
    ip_udp_t socket;
    char name[DNS_NAME + 1];   /* As asked, lower case, for the cache; the found name in reverse. */
    char target[DNS_NAME + 1]; /* The name queried now, after CNAMEs, or the .arpa name in reverse. */
    uint32_t address, ttl, now, due;
    uint16_t id;
    uint8_t attempt, depth, failures;
    bool open, pending, next, reverse;
    int8_t result; /* IP_AGAIN while running. */
} dns_query_t;

void dns_init(dns_t *d, ip_stack_t *s);
/* Zero leaves a slot empty. The cache is kept. */
void dns_servers(dns_t *d, uint32_t first, uint32_t second);
void dns_flush(dns_t *d);
/* A host name: at most 253 characters, labels of 1 to 63 letters,
 * digits, hyphens or underscores without a hyphen at either end, and an
 * optional trailing dot. */
bool dns_valid(const char *name);
/* IP_OK with q->address from a literal a.b.c.d or the cache, IP_AGAIN
 * while a query runs, or an error. */
int dns_resolve(dns_t *d, dns_query_t *q, const char *name, uint32_t now);
/* The name of an address, by a PTR query of its in-addr.arpa name.
 * IP_AGAIN while it runs, then IP_OK with the name in q->name, or an
 * error as dns_resolve has them. Not cached. */
int dns_reverse(dns_t *d, dns_query_t *q, uint32_t address, uint32_t now);
/* IP_AGAIN, IP_OK with q->address, or a negative error. */
int dns_step(dns_query_t *q, uint32_t now);
void dns_cancel(dns_query_t *q);
/* Read a possibly compressed name at offset at of a message into
 * lower-case dotted form. Returns false for a bad name, a loop or a
 * pointer outside the message. *next is the offset after the name. */
bool dns_name(const uint8_t *message, size_t size, size_t at, char out[DNS_NAME + 1],
              size_t *next);
