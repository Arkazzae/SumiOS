#pragma once
#include "portal.h"
#include "../usb/ncm.h"
#include "../card/files.h"
#include "portal/auth.h"
#include "portal/mdns.h"
#include "portal/path.h"
#include "../../../components/portal_usb/dhcp.h"

/* Fixed working set. The Portal borrows the inactive package page. */
enum { CLIENTS = 3, MSS = 1460, REQUEST = 3072, HEADER = 512, BODY = 13600 };
typedef struct {
    uint8_t bytes[HEADER + BODY];
    char path[PORTAL_PATH_MAX + 1], agent[128];
    os_file_t *file;
    unsigned used, at, left, expected;
    uint32_t file_left;
    enum { HEADERS, PAIR, UPLOAD, REPLY } state;
    int session;
    uint8_t hash[32];
} http_t;

typedef struct {
    enum { FREE, SYN_RCVD, OPEN, CLOSING, TIME_WAIT } state;
    uint16_t port, window, mss;
    uint32_t tx, rx, sent, last;
    unsigned retries, length;
    uint8_t flags, data[MSS];
    bool eof;
    http_t http;
} client_t;

typedef struct {
    ncm_t usb;
    portal_auth_t auth;
    portal_mdns_t dns;
    client_t clients[CLIENTS];
    uint32_t now, last_dns, counter;
    int battery;
    uint16_t serial;
    uint8_t mac[6], peer[6], secret[32];
    bool failed;
} s3_net_t;

/* A single direct peer, no routing or forwarding to a second interface. */
s3_net_t *s3_net_memory(void);
unsigned net_step(s3_net_t *net, const uint8_t *in, unsigned size, uint8_t *out);
unsigned tcp_input(s3_net_t *net, const uint8_t *in, unsigned size, uint8_t *out);
unsigned tcp_tick(s3_net_t *net, uint8_t *out);
void http_input(s3_net_t *net, http_t *h, const uint8_t *data, unsigned size);
int http_output(s3_net_t *net, http_t *h, uint8_t *out, unsigned room);
void http_cancel(http_t *h);

static inline unsigned be16(const uint8_t *p) { return p[0] * 256u + p[1]; }
static inline uint32_t be32(const uint8_t *p) { return (be16(p) << 16) | be16(p + 2); }
static inline void put16(uint8_t *p, unsigned x) { p[0] = x >> 8; p[1] = x; }
static inline void put32(uint8_t *p, uint32_t x) { put16(p, x >> 16); put16(p + 2, x); }
