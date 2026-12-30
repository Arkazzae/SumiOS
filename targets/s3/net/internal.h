#pragma once
#include "portal.h"
#include "../ip/ip.h"
#include "../usb/ncm.h"
#include "../svc/net.h"
#include "shop.h"
#include "portal/auth.h"
#include "portal/json.h"
#include "portal/mdns.h"
#include "portal/path.h"
#include "usb_dhcp.h"

/* Fixed working set, in memory that only the Portal's mode has. A
 * browser opens six connections, and two more may still be closing. Each
 * carries one request. README.md has the numbers. */
enum {
    CLIENTS = 8,
    WINDOW = 1460,        /* One MSS arrives at a time. */
    SEND = 2 * 1460,      /* Two leave, so no answer waits for a delayed ACK. */
    ROOM = SETTINGS_ROOM, /* Work that needs more, one request at a time. */
    HEADS = 10000,        /* ms for the whole head of a request. */
    SILENT = 3000,        /* ms for its first byte once every place is taken. */
    HOLD = 10000,         /* ms with the room, whatever the peer does. */
    PATIENCE = 20000,     /* ms to wait for the room or for a file. */
    QUIET = 30000,        /* ms with no byte moving. */
    BURST = 4,            /* ms of steps without a pause. */
    LINGER = 2,           /* ms without a pause after the last packet. */
    FORGOTTEN = 600000,   /* ms without use before Wi-Fi's Portal ends. */
    WRONG_CODES = 10,     /* That end it, however far apart they come. */
};

enum { HTTP_HEAD, HTTP_WAIT, HTTP_BODY, HTTP_LIST, HTTP_SEEK, HTTP_SHOP, HTTP_REPLY };

/* One request and its answer, apart from what carries them. The carrier
 * lends http_input a buffer of SEND bytes that nothing has been sent from
 * yet: the head is read there and the answer begins there. */
typedef struct {
    char path[PORTAL_PATH_MAX + 1]; /* The browser's name while it pairs. */
    uint8_t hash[32];
    os_file_t *file;
    const uint8_t *from; /* What follows the buffer when it is no file. */
    uint32_t left;       /* Bytes of it. */
    uint32_t used, expected;
    uint32_t since;      /* A time, where a piece of a package begins, or the first byte of a range. */
    uint32_t place;      /* In a folder or in the list of apps, the Store's token, or a range's last byte. */
    uint32_t began, until; /* The carrier cuts the connection then. */
    uint16_t ready;        /* Bytes of the answer in the buffer. */
    int8_t session;
    uint8_t handler;
    bool dated; /* An upload may only replace what is not newer than since. */
    bool posted; /* Settings or a network to change, not only to read, or a file for the Store. */
    bool ranged; /* Only a part of a file: since to place, */
    bool tail;   /* or its last bytes, as many as place says. */
    bool alone;  /* A timer of the page asks, and not its owner. */
    uint8_t state; /* HTTP_HEAD and so on. A byte, as the plan of the RAM has no room for more. */
} http_t;

typedef struct {
    ip_tcp_t tcp;
    bool open, closing;
    bool cut; /* To be reset, once the link can say so. */
    uint8_t rx[WINDOW], tx[SEND];
    http_t http;
} client_t;

typedef struct {
    union { /* What carries the Portal, as `wifi` says. */
        struct { /* The cable: a stack of its own with one private link. */
            ncm_t usb;
            ip_stack_t ip;
            ip_link_t link;
            ip_udp_t dhcp;
        };
        struct { /* Wi-Fi: the link and the stack of the services. */
            ip_link_t *link;
            uint32_t address; /* It had this one when the Portal looked last. */
            uint32_t from;    /* Who sent what http_input reads. */
            uint32_t asked;   /* When a browser that is paired last asked for something. */
            uint8_t wrong;    /* Codes, never forgotten while the Portal runs. */
            bool waits;       /* For the network. */
        } air;
    };
    ip_udp_t mdns;
    ip_listen_t web;
    ip_tcp_t *pool[CLIENTS];
    portal_auth_t auth;
    portal_mdns_t dns;
    portal_mdns_packet_t pending;
    client_t clients[CLIENTS];
    _Alignas(16) uint8_t room[ROOM];
    http_t *holder; /* Who has the room. */
    portal_json_t list;
    shop_send_t send; /* A package that the browser sends. */
    uint32_t now, last_dns;
    uint32_t packets, active, burst; /* Seen last, and when they came and the steps began. */
    uint8_t turn;  /* The connection the next step begins with. */
    int8_t battery;
    uint8_t mac[6], peer[6];
    bool wifi;
    bool failed, broken, queued;
    bool full;     /* Every connection is in use. */
    bool counting; /* The free space of the card is not known yet. */
    bool eager;    /* The next step is due at once. */
    bool changed;  /* Settings that the screen shows. */
    bool app;      /* See s3_portal_step. */
} s3_net_t;

/* The cable: a single direct peer, no routing or forwarding to a second
 * interface. */
void net_start(s3_net_t *net, const uint8_t seed[32]);
void net_begin(s3_net_t *net, uint32_t now);
/* Wi-Fi: this link of the services, once it has an address. False when
 * something else has a port of the Portal. */
bool net_air(s3_net_t *net, ip_link_t *link, uint32_t now);
void net_air_moved(s3_net_t *net); /* The link has another address. */
void net_step(s3_net_t *net, uint32_t now);
void net_stop(s3_net_t *net);
/* The address that browsers use. */
static inline uint32_t net_address(const s3_net_t *net) { return net->wifi ? net->air.address : USB_ADDRESS; }
void http_begin(s3_net_t *net, http_t *h);
/* What ends without a request, once in each step. */
void http_tick(s3_net_t *net);
/* An app opens or is open: what adds an app to flash ends. */
void http_yield(s3_net_t *net);
bool http_writes(const s3_net_t *net); /* Something adds an app to flash. */
/* The bytes taken. What is left waits with the peer. Called with none as
 * well, for a request that waits or works in steps. */
unsigned http_input(s3_net_t *net, http_t *h, const uint8_t *data, unsigned size, uint8_t *buffer);
/* The next bytes of an answer in HTTP_REPLY, or -1 to cut it off. */
int http_output(s3_net_t *net, http_t *h, uint8_t *out, unsigned room);
bool http_done(const http_t *h); /* The answer is out. */
bool http_over(const http_t *h); /* And the request had come to its end. */
void http_end(s3_net_t *net, http_t *h);

static inline unsigned be16(const uint8_t *p) { return p[0] * 256u + p[1]; }
static inline uint32_t be32(const uint8_t *p) { return (be16(p) << 16) | be16(p + 2); }
static inline void put16(uint8_t *p, unsigned x) { p[0] = x >> 8; p[1] = x; }
static inline void put32(uint8_t *p, uint32_t x) { put16(p, x >> 16); put16(p + 2, x); }
