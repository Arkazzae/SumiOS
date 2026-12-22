/* The service transport (transport.h) on the native IPv4 stack. One
 * stack, one resolver and one service link are bound by pointer. Only a
 * link that is up, has an address and a default route and is not
 * private may carry services. The USB cable is private, so services
 * never use it, even for an address on its own subnet.
 *
 * Handles, receive and send buffers are static. Name lookups run in the
 * background, and a closed connection finishes its FIN exchange in the
 * background for a bounded time. Call svc_stack_step after ip_input on
 * every scheduler turn. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "svc.h"
#include "../ip/dns.h"

/* One per service connection, plus one that may still be closing. */
#ifndef SVC_STACK_HANDLES
#define SVC_STACK_HANDLES (SVC_CONNECTIONS + 1)
#endif
/* The Portal's eight clients (CLIENTS in net/internal.h) count against
 * the same IP_TCP_MAX when the cable and a service link share a stack. */
#define SVC_STACK_PORTAL 8
_Static_assert(SVC_STACK_HANDLES + SVC_STACK_PORTAL <= IP_TCP_MAX,
               "service handles must leave the Portal its TCP slots");

enum {
    SVC_STACK_RX = 2 * IP_MSS, /* the largest receive window offered */
    SVC_STACK_TX = 2 * TLS_SEND,
    SVC_STACK_CONNECT = 20000, /* ms for the SYN exchange */
    SVC_STACK_LINGER = 5000,   /* ms a closed connection may take to finish */
    /* Bytes a peer may still send after the close. Enough for the last
     * TLS records, such as session tickets: a reset for those could cost
     * a server the end of an upload that it has not read yet. */
    SVC_STACK_TAIL = 4096,
};

/* NULL unbinds and aborts every connection. Call between steps only. */
void svc_stack_bind(ip_stack_t *ip, dns_t *dns, ip_link_t *link);
/* A VPN tunnel on the same stack, NULL when none. Connections that
 * route into it are allowed next to the service link's. */
void svc_stack_tunnel(ip_link_t *link);
/* True when the bound link may carry services now. */
bool svc_stack_online(void);
/* Runs lookups, starts connections and finishes background closes. */
void svc_stack_step(uint32_t now);
/* Releases every handle at once, with a reset instead of a FIN. Only
 * svc_stack_bind calls it so far. */
void svc_stack_drop(void);
/* Handles not free, including those still closing. */
unsigned svc_stack_busy(void);
