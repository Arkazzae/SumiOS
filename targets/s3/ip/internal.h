#pragma once
#include "ip.h"
#include <string.h>

enum {
    ETH_IP = 0x800,
    ETH_ARP = 0x806,
    PROTO_ICMP = 1,
    PROTO_TCP = 6,
    PROTO_UDP = 17,
    HEADERS = 34, /* Ethernet and IPv4 without options. */
};

#define IP_BROADCAST 0xffffffffu

static inline unsigned be16(const uint8_t *p) { return p[0] << 8 | p[1]; }
static inline uint32_t be32(const uint8_t *p) { return (uint32_t)be16(p) << 16 | be16(p + 2); }
static inline void put16(uint8_t *p, unsigned x) { p[0] = x >> 8; p[1] = x; }
static inline void put32(uint8_t *p, uint32_t x) { put16(p, x >> 16); put16(p + 2, x); }
/* Wrapping comparisons of sequence numbers and times. */
static inline bool before(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }
static inline bool due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

/* The ones' complement sum, folded but not inverted. */
uint32_t ip_sum(const uint8_t *p, size_t size, uint32_t sum);
uint32_t ip_pseudo(uint32_t source, uint32_t destination, unsigned protocol, unsigned size);
unsigned ip_index(const ip_stack_t *s, const ip_link_t *link);
/* The largest TCP segment the link carries. */
static inline unsigned ip_link_mss(const ip_link_t *link)
{
    unsigned mss = (link && link->mtu ? link->mtu : IP_MTU) - 40;
    return mss < IP_MSS ? mss : IP_MSS;
}
/* Pick the link and the next hop and fill in the Ethernet header. On
 * success the frame's IPv4 payload starts at HEADERS. */
uint8_t *ip_frame(ip_stack_t *s, ip_link_t **link, uint32_t destination, int *error);
/* Finish the IPv4 header and the transport checksum, then submit. A zero
 * ttl takes the default (255 on link-local multicast, 64 otherwise). */
bool ip_send(ip_stack_t *s, ip_link_t *link, uint8_t *frame, uint32_t source,
             uint32_t destination, unsigned protocol, unsigned size, uint8_t ttl);

void tcp_input(ip_stack_t *s, ip_link_t *link, uint32_t source, uint32_t destination,
               const uint8_t *segment, unsigned size);
void tcp_output(ip_stack_t *s);
void tcp_moved(ip_stack_t *s, ip_link_t *link, uint32_t address);
uint32_t tcp_wait(const ip_stack_t *s, uint32_t now);
void tcp_clear(ip_stack_t *s);
