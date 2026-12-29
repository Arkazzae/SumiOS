/* IPv4 for the native ESP32-S3 build: Ethernet II links, ARP, IPv4,
 * ICMP echo, UDP and TCP. One ip_stack_t holds the whole core. The
 * caller decides where it lives and polls it from the scheduler. Nothing
 * blocks and nothing is allocated. Sockets, connections and buffers are
 * owned by the caller and registered with the stack.
 *
 * Addresses are host order: a.b.c.d is a << 24 | b << 16 | c << 8 | d.
 * Times are milliseconds modulo 2^32, as the scheduler counts them. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef IP_LINKS
#define IP_LINKS 2 /* Attached links, such as USB and Wi-Fi. */
#endif
#ifndef IP_TCP_MAX
#define IP_TCP_MAX 10 /* Open TCP connections at once, both directions. */
#endif
#ifndef IP_TIME_WAIT
#define IP_TIME_WAIT 8 /* Closed connections remembered for 2 MSL. */
#endif
#ifndef IP_ARP
#define IP_ARP 8
#endif

enum {
    IP_MTU = 1500,
    IP_FRAME = 1514, /* Ethernet II header and payload, no frame check sequence. */
    IP_MSS = 1460,
    IP_BUDGET = 8,   /* Received frames handled per link and poll. */
};

typedef enum {
    IP_OK = 0,
    IP_AGAIN = -1,     /* Try again on a later poll: link busy or address not resolved yet. */
    IP_EINVAL = -2,
    IP_EUNREACH = -3,  /* No link, no address or no route. */
    IP_EINUSE = -4,
    IP_EFULL = -5,     /* IP_TCP_MAX connections are open. */
    IP_ERESET = -6,    /* The peer reset the connection. */
    IP_EREFUSED = -7,  /* The peer refused to connect. */
    IP_ETIMEDOUT = -8, /* Retries or the caller's deadline ran out. */
    IP_EABORTED = -9,  /* This side aborted, or the link lost its address. */
} ip_error_t;

/* A link carries Ethernet II frames. Its driver fills in ops, context
 * and mac and sets up when the medium is usable. */
typedef struct {
    /* A transmit buffer of IP_FRAME bytes, or NULL while the link is busy.
     * The same buffer comes back until submit. */
    uint8_t *(*buffer)(void *context);
    /* Send size bytes from the buffer. Never blocks. */
    bool (*submit)(void *context, unsigned size);
    /* The next received frame, valid until the next call. Zero when none. */
    unsigned (*receive)(void *context, const uint8_t **frame);
} ip_link_ops_t;

typedef struct {
    const ip_link_ops_t *ops;
    void *context;
    uint8_t mac[6];
    bool up;
    /* Accept only sources on the link's own subnet and never route past
     * it. The USB cable uses this, so it can never reach the Internet. */
    bool private;
    uint32_t address, mask, gateway; /* Set with ip_configure. */
    uint32_t group; /* One IPv4 multicast group to receive, or 0. */
    /* A layer-3 tunnel, such as WireGuard: no ARP, no broadcast and never
     * a default route. It routes the network gateway/mask, which need not
     * hold its own address, so ip_configure takes the network as the
     * gateway. buffer returns room for an IPv4 packet after a 14-byte
     * header the stack fills and the driver ignores. Received packets
     * come in through ip_deliver, so receive is never called. */
    bool tunnel;
    uint16_t mtu; /* The largest IPv4 packet, IP_MTU when 0. TCP's MSS follows it. */
} ip_link_t;

typedef struct {
    uint32_t received, sent, dropped, fragments, checksum, unreachable;
} ip_stats_t;

typedef struct ip_udp ip_udp_t;
typedef struct ip_tcp ip_tcp_t;
typedef struct ip_listen ip_listen_t;

typedef struct {
    uint32_t address, expires, retry;
    uint8_t mac[6], link, state, tries;
} ip_arp_t;

typedef struct {
    uint32_t local, remote, send, receive, expires;
    uint16_t local_port, remote_port;
    uint8_t link, used;
} ip_wait_t;

typedef struct {
    ip_link_t *links[IP_LINKS];
    ip_arp_t arp[IP_ARP];
    ip_wait_t wait[IP_TIME_WAIT];
    ip_tcp_t *tcp;
    ip_listen_t *listeners;
    ip_udp_t *udp;
    uint8_t secret[32];
    uint32_t counter, now;
    uint16_t ident;
    ip_stats_t stats;
} ip_stack_t;

/* The seed keys initial sequence numbers (RFC 6528), ephemeral ports and
 * protocol identifiers. Take it from a strong source. */
void ip_init(ip_stack_t *s, const uint8_t seed[32], uint32_t now);
/* Abort every connection without sending anything, then clear. */
void ip_clear(ip_stack_t *s);
bool ip_attach(ip_stack_t *s, ip_link_t *link);
/* Take a link away again. Connections on its address end with IP_EABORTED. */
void ip_detach(ip_stack_t *s, ip_link_t *link);
/* An IPv4 packet that arrived on link outside its receive call, as a
 * tunnel's decrypted packets do. It may be answered at once. */
void ip_deliver(ip_stack_t *s, ip_link_t *link, const uint8_t *packet, size_t size);
/* Set or clear (address 0) the link's IPv4 configuration. Connections
 * that used an address the link no longer has end with IP_EABORTED. */
void ip_configure(ip_stack_t *s, ip_link_t *link, uint32_t address, uint32_t mask, uint32_t gateway);
/* A permanent neighbour, as for a cable with exactly one host. */
bool ip_arp_add(ip_stack_t *s, ip_link_t *link, uint32_t address, const uint8_t mac[6]);
/* The MAC of a neighbour in the link's own subnet that has answered lately,
 * or false. Asks nobody. */
bool ip_neighbour(ip_stack_t *s, const ip_link_t *link, uint32_t address, uint8_t mac[6]);
/* The link that a packet to this address leaves by when its socket is
 * bound to none, or NULL. */
ip_link_t *ip_way(ip_stack_t *s, uint32_t address);
/* A host in the link's own subnet: not the link itself, nor the subnet's
 * first or last address. */
bool ip_near(const ip_link_t *link, uint32_t address);
/* Bytes from a generator keyed by the seed. Never fails. */
void ip_random(ip_stack_t *s, void *out, size_t size);

/* A poll is ip_input, the caller's own work, then ip_output. Running the
 * caller in between lets an answer and its ACK leave in one segment. */
void ip_input(ip_stack_t *s, uint32_t now);
void ip_output(ip_stack_t *s, uint32_t now);
void ip_poll(ip_stack_t *s, uint32_t now);
/* Milliseconds until a timer needs ip_output, or UINT32_MAX. */
uint32_t ip_wait(const ip_stack_t *s, uint32_t now);

/* UDP. A socket bound to a link receives only from it and sends through
 * it, which broadcasts need. A socket on any link follows the routes. */
typedef struct {
    ip_link_t *link;
    uint32_t source, destination;
    uint16_t source_port, destination_port;
    const uint8_t *data;
    size_t size;
    uint8_t icmp; /* 0 for UDP or an echo reply; 11 or 3 for an error about our probe. */
} ip_datagram_t;
typedef void ip_udp_fn(void *context, ip_udp_t *socket, const ip_datagram_t *datagram);
struct ip_udp {
    ip_udp_t *next;
    ip_link_t *link;
    ip_udp_fn *receive;
    void *context;
    uint16_t port;
};
/* Port 0 picks a random free port from 49152 to 65535 (RFC 6056). */
int ip_udp_open(ip_stack_t *s, ip_udp_t *u, ip_link_t *link, uint16_t port, ip_udp_fn *receive,
                void *context);
void ip_udp_close(ip_stack_t *s, ip_udp_t *u);
/* Up to IP_MTU - 28 bytes in one datagram. IP_AGAIN leaves nothing sent:
 * the link was busy or ARP is still resolving the next hop. */
int ip_udp_send(ip_stack_t *s, ip_udp_t *u, uint32_t address, uint16_t port, const void *data,
                size_t size);
/* Without the copy: room for up to IP_MTU - 28 bytes of payload in the
 * outgoing link's buffer, or NULL with the error. Fill it, then commit
 * to the same address before any other send on that link. */
uint8_t *ip_udp_space(ip_stack_t *s, ip_udp_t *u, uint32_t address, int *error);
int ip_udp_commit(ip_stack_t *s, ip_udp_t *u, uint32_t address, uint16_t port, size_t size);
/* The memory from `from` on goes to somebody else: close every socket in
 * it, also an echo socket, without touching it. */
void ip_udp_forget(ip_stack_t *s, const void *from, size_t size);

/* ICMP echo. The socket is a UDP socket with port 0, which no datagram
 * matches, one for each link. receive gets every reply with a right
 * checksum that the link brings: the identifier is its source_port, the
 * sequence number its destination_port, and datagram->icmp is 0. It also
 * gets a Time Exceeded (icmp 11) or a Destination Unreachable (icmp 3)
 * for an echo we sent: the reporting router is the source, and the
 * identifier and sequence come from the echo quoted in the report.
 * Whether a reply answers something is for the caller to compare. Close
 * it with ip_udp_close. */
int ip_echo_open(ip_stack_t *s, ip_udp_t *u, ip_link_t *link, ip_udp_fn *receive, void *context);
/* One request with up to IP_MTU - 28 bytes of data. IP_AGAIN as above. */
int ip_echo_send(ip_stack_t *s, ip_udp_t *u, uint32_t address, uint16_t identifier,
                 uint16_t sequence, const void *data, size_t size);
/* The same with a chosen IP TTL (1 to 255), so a caller can trace a path
 * hop by hop. A zero ttl takes the default, as ip_echo_send does. */
int ip_echo_send_ttl(ip_stack_t *s, ip_udp_t *u, uint32_t address, uint16_t identifier,
                     uint16_t sequence, const void *data, size_t size, uint8_t ttl);

/* TCP. The caller owns each ip_tcp_t and its two buffers. The receive
 * window is the free space of rx, so a buffer of one MSS still works.
 * Buffers are 1 to 65535 bytes. A connection in CLOSED keeps its error
 * until ip_tcp_release or ip_tcp_init makes it FREE again. */
typedef enum {
    IP_TCP_FREE,
    IP_TCP_CLOSED,
    IP_TCP_SYN_SENT,
    IP_TCP_SYN_RECEIVED,
    IP_TCP_ESTABLISHED,
    IP_TCP_FIN_WAIT_1,
    IP_TCP_FIN_WAIT_2,
    IP_TCP_CLOSE_WAIT,
    IP_TCP_CLOSING,
    IP_TCP_LAST_ACK,
} ip_tcp_state_t;

enum {
    IP_TCP_READABLE = 1, /* ip_tcp_read returns data. */
    IP_TCP_WRITABLE = 2, /* ip_tcp_write takes data. */
    IP_TCP_EOF = 4,      /* The peer closed and every byte has been read. */
    IP_TCP_DONE = 8,     /* CLOSED. ip_tcp_error says why. */
};

struct ip_tcp {
    ip_tcp_t *next;
    ip_link_t *link;
    uint8_t *rx, *tx;
    uint32_t local, remote;
    /* RFC 9293 SND.UNA, SND.NXT, the highest SND.NXT, SND.WL1, SND.WL2,
     * ISS, RCV.NXT and the right edge of the advertised window. */
    uint32_t una, nxt, top, wl1, wl2, iss, rcv, adv;
    uint32_t cwnd, ssthresh, srtt, rttvar, rto, rtt_seq, rtt_start, due, deadline, last;
    uint16_t local_port, remote_port, rx_size, tx_size, rx_at, rx_used, tx_at, tx_used;
    uint16_t window, mss, flags, generation;
    uint8_t state, retries, duplicates;
    int8_t error;
};

struct ip_listen {
    ip_listen_t *next;
    ip_link_t *link;
    ip_tcp_t *const *pool; /* FREE connections take incoming SYNs. */
    unsigned count;
    uint16_t port;
    /* Set after ip_tcp_listen: hear only hosts of the link's own subnet
     * (ip_near). Others get no answer at all, not even a refusal. */
    bool near;
};

void ip_tcp_init(ip_tcp_t *c, void *rx, size_t rx_size, void *tx, size_t tx_size);
/* Start an active open. Poll for ESTABLISHED or CLOSED. */
int ip_tcp_connect(ip_stack_t *s, ip_tcp_t *c, uint32_t address, uint16_t port);
/* Passive open on one link, or any link when link is NULL. */
int ip_tcp_listen(ip_stack_t *s, ip_listen_t *l, ip_link_t *link, uint16_t port,
                  ip_tcp_t *const *pool, unsigned count);
void ip_tcp_unlisten(ip_stack_t *s, ip_listen_t *l);

size_t ip_tcp_read(ip_tcp_t *c, void *out, size_t size);
/* The longest contiguous run of received bytes, consumed with ip_tcp_consume. */
size_t ip_tcp_peek(const ip_tcp_t *c, const uint8_t **data);
void ip_tcp_consume(ip_tcp_t *c, size_t size);
/* Queue bytes. Returns how many fitted. */
size_t ip_tcp_write(ip_tcp_t *c, const void *data, size_t size);
/* The longest contiguous free run for zero-copy writes, then ip_tcp_commit. */
size_t ip_tcp_space(ip_tcp_t *c, uint8_t **space);
void ip_tcp_commit(ip_tcp_t *c, size_t size);
/* Send FIN after the queued bytes and keep reading. */
void ip_tcp_shutdown(ip_tcp_t *c);
/* Shut down and drop anything that arrives from now on. */
void ip_tcp_close(ip_tcp_t *c);
/* After ip_tcp_close, once the peer has the FIN and will send nothing but
 * its own: go to CLOSED without waiting for that. TIME-WAIT answers it.
 * False while the FIN is not acknowledged. */
bool ip_tcp_leave(ip_stack_t *s, ip_tcp_t *c);
/* Send RST if synchronized and go to CLOSED with IP_EABORTED. */
void ip_tcp_abort(ip_stack_t *s, ip_tcp_t *c);
/* Return a CLOSED connection to FREE. */
void ip_tcp_release(ip_tcp_t *c);
/* End the connection with IP_ETIMEDOUT at this time. Zero disables it. */
void ip_tcp_deadline(ip_tcp_t *c, uint32_t at);
/* Turn off the Nagle algorithm (RFC 1122 4.2.3.4) for small writes. */
void ip_tcp_nodelay(ip_tcp_t *c, bool on);
unsigned ip_tcp_events(const ip_tcp_t *c);
static inline ip_tcp_state_t ip_tcp_state(const ip_tcp_t *c) { return (ip_tcp_state_t)c->state; }
static inline int ip_tcp_error(const ip_tcp_t *c) { return c->error; }
