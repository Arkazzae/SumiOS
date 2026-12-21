/* The network under the services: one IPv4 stack, DHCP on the service
 * link, the resolver, SNTP and the transport adapter, all advanced from
 * one scheduler callback that also steps the service fibers.
 *
 * Only a link with a real default route may carry services. The USB
 * cable (the Portal's link) is private, carries no Internet by design and
 * is refused here. Until a Wi-Fi station attaches a link, nothing is
 * online and every service reports offline. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../ip/dhcp.h"
#include "../ip/dns.h"
#include "../ip/sntp.h"
#include "../scheduler.h"

#ifndef SVC_NTP_HOST
#define SVC_NTP_HOST "pool.ntp.org" /* as in the release firmware */
#endif

enum {
    SVC_NET_POLL = 2,       /* ms between polls of an attached link */
    SVC_NET_RETRY = 30000,  /* ms before a failed time request is repeated */
};

/* Set up the stack. set receives the time from SNTP. */
void svc_net_start(const uint8_t seed[32], sntp_set_fn *set, uint32_t now);
/* Attach the link that may carry services and ask DHCP for a lease.
 * False for a private link or a second link. */
bool svc_net_attach(ip_link_t *link, uint32_t now);
/* Take the service link away: the lease and every connection end. Nothing
 * is sent. Never from inside svc_net_run. */
void svc_net_detach(void);
/* Ask for the time again as soon as the link is online, or, with false,
 * do not ask although no server has answered yet. */
void svc_net_sync(bool ask);
/* True until the last request has been answered, also without a link. */
bool svc_net_syncing(void);
/* The scheduler callback: ip_input, DHCP, the clock, the adapter, the
 * service fibers, ip_output. Runs on the scheduler's stack, never from
 * an interrupt, so fibers switch only here. */
void svc_net_run(void *context, uint32_t now);
/* Milliseconds until svc_net_run has work, UINT32_MAX for none. */
uint32_t svc_net_due(uint32_t now);
/* Arm a scheduler task for svc_net_run, or cancel it when idle. */
void svc_net_arm(s3_task_t *task, uint32_t now);
/* True while a link with a default route and a resolver is up. */
bool svc_net_online(void);
/* True once SNTP has set the clock. */
bool svc_net_clock_set(void);
const dhcp_t *svc_net_lease(void);
ip_stack_t *svc_net_stack(void);
dns_t *svc_net_dns(void);
/* The service link, NULL before one attaches. */
ip_link_t *svc_net_link(void);

/* One more piece of work on every turn, after ip_input: the VPN session
 * (vpn.c) while it runs. due says when it next has work. NULLs remove it.
 * A hook, so a build without the VPN links none of it. */
typedef void svc_net_step_fn(uint32_t now);
typedef uint32_t svc_net_due_fn(uint32_t now);
void svc_net_hook(svc_net_step_fn *step, svc_net_due_fn *due);

#ifdef SVC_TEST_NET
/* QEMU only: slirp leaves the router and DNS options out of its leases
 * under restrict=on. These fill what a lease leaves out. */
void svc_net_test_route(uint32_t router, uint32_t dns);
#endif
