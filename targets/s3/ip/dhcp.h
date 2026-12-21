/* DHCP client (RFC 2131) for one link. It configures the link through
 * ip_configure and keeps the lease alive: renew at T1, rebind at T2,
 * start again on NAK or expiry. Poll dhcp_step after ip_input. */
#pragma once
#include "ip.h"

typedef enum {
    DHCP_OFF,
    DHCP_SELECTING,  /* DISCOVER sent, waiting for an OFFER. */
    DHCP_REQUESTING, /* REQUEST sent for an offer. */
    DHCP_BOUND,
    DHCP_RENEWING,   /* Unicast REQUEST to the server after T1. */
    DHCP_REBINDING,  /* Broadcast REQUEST after T2. */
} dhcp_state_t;

typedef struct {
    ip_stack_t *stack;
    ip_link_t *link;
    ip_udp_t socket;
    dhcp_state_t state;
    uint32_t xid, server, offered;
    /* The lease: address, mask, first router and up to two DNS servers. */
    uint32_t address, mask, router, dns[2];
    /* Seconds from the server, and seconds since the lease began. */
    uint32_t lease, t1, t2, held, retry;
    /* Milliseconds: the last step, the part of a second not yet in held,
     * when the current exchange began and the next retransmission. */
    uint32_t now, tick, begun, due;
    uint8_t tries;
    bool pending; /* A message waits for the link or for ARP. */
    bool changed; /* Set on each new, lost or changed lease. Clear it after reading. */
} dhcp_t;

/* Open UDP port 68 on the link and send the first DISCOVER. */
int dhcp_start(dhcp_t *d, ip_stack_t *s, ip_link_t *link, uint32_t now);
void dhcp_step(dhcp_t *d, uint32_t now);
/* Close the socket and clear the link's address. No RELEASE is sent. */
void dhcp_stop(dhcp_t *d);
