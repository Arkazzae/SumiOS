#pragma once
#include "portal.h"
#include "../ip/ip.h"
#include "../usb/ncm.h"
#include "../card/files.h"
#include "portal/auth.h"
#include "portal/mdns.h"
#include "portal/path.h"
#include "usb_dhcp.h"

/* Fixed working set. The Portal borrows the inactive package page. Each
 * connection has one MSS to send and one to receive, so the cable stays
 * stop-and-wait and a file chunk is read once. */
enum { CLIENTS = 3, WINDOW = 1460, REQUEST = 3072, HEADER = 512, BODY = 13600, QUIET = 30000 };
typedef struct {
    uint8_t bytes[HEADER + BODY];
    char path[PORTAL_PATH_MAX + 1], agent[128];
    os_file_t *file;
    const uint8_t *page; /* What follows the bytes when it is no file. */
    unsigned used, at, left, expected;
    uint32_t file_left;
    enum { HEADERS, PAIR, UPLOAD, SERVICE, REPLY } state;
    int session;
    uint8_t hash[32];
} http_t;

typedef struct {
    ip_tcp_t tcp;
    uint16_t generation;
    bool busy, closing;
    uint8_t rx[WINDOW], tx[WINDOW];
    http_t http;
} client_t;

typedef struct {
    ncm_t usb;
    ip_stack_t ip;
    ip_link_t link;
    ip_udp_t dhcp, mdns;
    ip_listen_t web;
    ip_tcp_t *pool[CLIENTS];
    portal_auth_t auth;
    portal_mdns_t dns;
    portal_mdns_packet_t pending;
    client_t clients[CLIENTS];
    uint32_t now, last_dns;
    int battery;
    uint8_t mac[6], peer[6];
    bool failed, broken, queued;
} s3_net_t;

/* A single direct peer, no routing or forwarding to a second interface. */
s3_net_t *s3_net_memory(void);
void net_start(s3_net_t *net, const uint8_t seed[32]);
void net_begin(s3_net_t *net, uint32_t now);
void net_step(s3_net_t *net, uint32_t now);
void net_stop(s3_net_t *net);
void http_input(s3_net_t *net, http_t *h, const uint8_t *data, unsigned size);
int http_output(s3_net_t *net, http_t *h, uint8_t *out, unsigned room);
void http_cancel(http_t *h);

static inline unsigned be16(const uint8_t *p) { return p[0] * 256u + p[1]; }
static inline uint32_t be32(const uint8_t *p) { return (be16(p) << 16) | be16(p + 2); }
static inline void put16(uint8_t *p, unsigned x) { p[0] = x >> 8; p[1] = x; }
static inline void put32(uint8_t *p, uint32_t x) { put16(p, x >> 16); put16(p + 2, x); }
