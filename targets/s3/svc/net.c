/* One scheduler callback runs the whole service network. Nothing here
 * runs from an interrupt, and the fibers switch only inside
 * svc_tasks_step, so PS.INTLEVEL stays as the runtime left it. */
#include <string.h>
#include "net.h"
#include "stack.h"
#include "tasks.h"

typedef enum { CLOCK_WAIT, CLOCK_LOOKUP, CLOCK_ASK, CLOCK_SET } clock_phase_t;

static struct {
    ip_stack_t ip;
    dns_t dns;
    dhcp_t dhcp;
    ip_link_t *link;
    dns_query_t ntp;
    sntp_t sntp;
    sntp_set_fn *set;
    uint32_t retry;
    clock_phase_t clock;
    bool started, timed;
    svc_net_step_fn *step;
    svc_net_due_fn *due;
#ifdef SVC_TEST_NET
    uint32_t test_router, test_dns;
#endif
} net;

void svc_net_start(const uint8_t seed[32], sntp_set_fn *set, uint32_t now)
{
    memset(&net, 0, sizeof net);
    ip_init(&net.ip, seed, now);
    dns_init(&net.dns, &net.ip);
    net.set = set;
    net.started = true;
    svc_stack_bind(&net.ip, &net.dns, NULL);
}

bool svc_net_attach(ip_link_t *link, uint32_t now)
{
    if (!net.started || net.link || !link || link->private || !ip_attach(&net.ip, link))
        return false;
    net.link = link;
    svc_stack_bind(&net.ip, &net.dns, link);
    return dhcp_start(&net.dhcp, &net.ip, link, now) == IP_OK;
}

static void hush(void)
{
    dns_cancel(&net.ntp);
    sntp_stop(&net.sntp);
}

void svc_net_detach(void)
{
    if (!net.link)
        return;
    svc_stack_bind(&net.ip, &net.dns, NULL);
    hush();
    if (net.clock != CLOCK_SET)
        net.clock = CLOCK_WAIT;
    dhcp_stop(&net.dhcp);
    dns_servers(&net.dns, 0, 0);
    dns_flush(&net.dns);
    ip_detach(&net.ip, net.link);
    net.link = NULL;
}

void svc_net_sync(bool ask)
{
    hush();
    net.clock = ask ? CLOCK_WAIT : CLOCK_SET;
    net.retry = net.ip.now;
}

bool svc_net_online(void)
{
    return svc_stack_online();
}

bool svc_net_clock_set(void)
{
    return net.timed;
}

bool svc_net_syncing(void)
{
    return net.clock != CLOCK_SET;
}

const dhcp_t *svc_net_lease(void)
{
    return &net.dhcp;
}

ip_stack_t *svc_net_stack(void)
{
    return &net.ip;
}

void svc_net_hook(svc_net_step_fn *step, svc_net_due_fn *due)
{
    net.step = step;
    net.due = due;
}

dns_t *svc_net_dns(void)
{
    return &net.dns;
}

ip_link_t *svc_net_link(void)
{
    return net.link;
}

#ifdef SVC_TEST_NET
void svc_net_test_route(uint32_t router, uint32_t dns)
{
    net.test_router = router;
    net.test_dns = dns;
}
#endif

/* Follow a new, changed or lost lease: the default route and the
 * resolver's servers. The time is asked again on a new lease. */
static void lease(uint32_t now)
{
    const dhcp_t *d = &net.dhcp;
    bool bound = d->state == DHCP_BOUND || d->state == DHCP_RENEWING || d->state == DHCP_REBINDING;
    uint32_t router = d->router, first = d->dns[0], second = d->dns[1];
#ifdef SVC_TEST_NET
    if (!router)
        router = net.test_router;
    if (!first)
        first = net.test_dns;
#endif
    if (!bound) {
        dns_servers(&net.dns, 0, 0);
        dns_flush(&net.dns);
        return;
    }
    if (net.link->gateway != router)
        ip_configure(&net.ip, net.link, d->address, d->mask, router);
    dns_servers(&net.dns, first, second);
    if (net.clock != CLOCK_SET) {
        dns_cancel(&net.ntp);
        sntp_stop(&net.sntp);
        net.clock = CLOCK_WAIT;
        net.retry = now;
    }
}

static void again(uint32_t now)
{
    sntp_stop(&net.sntp);
    net.clock = CLOCK_WAIT;
    net.retry = now + SVC_NET_RETRY;
}

static void done(void)
{
    net.clock = CLOCK_SET;
    net.timed = true;
}

static void ask(uint32_t now)
{
    int e = sntp_start(&net.sntp, &net.ip, net.ntp.address, net.set, NULL, now);
    if (e == IP_AGAIN)
        net.clock = CLOCK_ASK;
    else if (e == IP_OK)
        done();
    else
        again(now);
}

/* Look up the NTP server, then ask it once. Retried every 30 s until the
 * clock is set. The trust check refuses every host until then. */
static void clock_step(uint32_t now)
{
    int e;
    switch (net.clock) {
    case CLOCK_WAIT:
        if (!svc_stack_online() || (int32_t)(now - net.retry) < 0)
            return;
        e = dns_resolve(&net.dns, &net.ntp, SVC_NTP_HOST, now);
        if (e == IP_OK)
            ask(now);
        else if (e == IP_AGAIN)
            net.clock = CLOCK_LOOKUP;
        else
            again(now);
        return;
    case CLOCK_LOOKUP:
        e = dns_step(&net.ntp, now);
        if (e == IP_OK)
            ask(now);
        else if (e != IP_AGAIN)
            again(now);
        return;
    case CLOCK_ASK:
        e = sntp_step(&net.sntp, now);
        if (e == IP_OK)
            done();
        else if (e != IP_AGAIN)
            again(now);
        return;
    case CLOCK_SET:
        return;
    }
}

void svc_net_run(void *context, uint32_t now)
{
    (void)context;
    if (!net.started) {
        svc_tasks_step(now);
        return;
    }
    ip_input(&net.ip, now);
    if (net.link) {
        dhcp_step(&net.dhcp, now);
        if (net.dhcp.changed) {
            net.dhcp.changed = false;
            lease(now);
        }
        clock_step(now);
    }
    if (net.step)
        net.step(now);
    svc_stack_step(now);
    svc_tasks_step(now);
    /* What the fibers queued leaves with the ACKs of what they read. */
    ip_output(&net.ip, now);
}

uint32_t svc_net_due(uint32_t now)
{
    uint32_t due = svc_tasks_due(now);
    if (!net.started)
        return due;
    /* Received frames are only seen by polling the link. */
    if (net.link && due > SVC_NET_POLL)
        due = SVC_NET_POLL;
    uint32_t timers = ip_wait(&net.ip, now), extra = net.due ? net.due(now) : UINT32_MAX;
    if (extra < due)
        due = extra;
    return timers < due ? timers : due;
}

void svc_net_arm(s3_task_t *task, uint32_t now)
{
    uint32_t due = svc_net_due(now);
    if (due == UINT32_MAX) {
        s3_cancel(task);
        return;
    }
    /* Called on every pass of the loop: never push an earlier turn back. */
    if (task->armed && (int32_t)(task->due - (now + due)) <= 0)
        return;
    s3_arm(task, now, due, 0);
}
