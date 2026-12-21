/* The service room. Connections and fiber stacks, all static. Only the
 * scheduler's turn and the fibers it steps call in here, one at a time. */
#include "room.h"
#include "transport.h"
#include "../vault.h"

static svc_conn_t pool[SVC_CONNECTIONS];
/* The fiber that took each connection, NULL outside a fiber. */
static const s3_fiber_t *owner[SVC_CONNECTIONS];
/* Apart from the task control blocks, so an overflow past a canary
 * cannot reach the fiber the check reads. */
static uint8_t stacks[SVC_TASKS][SVC_TASK_STACK] __attribute__((aligned(16)));
/* Fibers waiting for a connection, first come first. */
static const s3_fiber_t *queue[SVC_ROOM_QUEUE];
static unsigned queued;
static svc_room_stats_t stats;

uint8_t *svc_room_stack(unsigned index)
{
    return index < SVC_TASKS ? stacks[index] : NULL;
}

/* A fiber that broke or ended can no longer give back or wait. */
static bool gone(const s3_fiber_t *f)
{
    return f && (f->state == S3_FIBER_BROKEN || f->state == S3_FIBER_DONE ||
                 f->state == S3_FIBER_IDLE);
}

static bool spare(unsigned i)
{
    return !pool[i].used || gone(owner[i]);
}

static bool any_spare(void)
{
    for (unsigned i = 0; i < SVC_CONNECTIONS; ++i)
        if (spare(i))
            return true;
    return false;
}

/* Drop waiters that broke or ended while parked. */
static void prune(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < queued; ++i)
        if (!gone(queue[i]))
            queue[n++] = queue[i];
    for (unsigned i = n; i < queued; ++i)
        queue[i] = NULL;
    queued = n;
}

static const s3_fiber_t *head(void)
{
    for (unsigned i = 0; i < queued; ++i)
        if (!gone(queue[i]))
            return queue[i];
    return NULL;
}

static void leave(const s3_fiber_t *f)
{
    unsigned n = 0;
    for (unsigned i = 0; i < queued; ++i)
        if (queue[i] != f)
            queue[n++] = queue[i];
    for (unsigned i = n; i < queued; ++i)
        queue[i] = NULL;
    queued = n;
}

static bool holds(const s3_fiber_t *f)
{
    for (unsigned i = 0; i < SVC_CONNECTIONS; ++i)
        if (pool[i].used && owner[i] == f)
            return true;
    return false;
}

/* The scheduler's test for the waiter: first in line and a connection free. */
static bool first(void *arg)
{
    return head() == arg && any_spare();
}

/* A connection whose fiber broke or ended is closed without
 * close_notify, since no fiber is left to wait for the peer. */
static void reclaim(unsigned i)
{
    svc_conn_t *c = &pool[i];
    tls_clear(&c->tls);
    if (c->tcp >= 0)
        svc_tcp_close(c->tcp);
    vault_wipe(c, sizeof *c);
    owner[i] = NULL;
    ++stats.reclaimed;
}

static svc_conn_t *grab(void)
{
    for (unsigned i = 0; i < SVC_CONNECTIONS; ++i) {
        if (!spare(i))
            continue;
        if (pool[i].used)
            reclaim(i);
        svc_conn_t *c = &pool[i];
        c->used = true;
        c->tcp = -1;
        c->timeout = 9000;
        c->identity = NULL;
        owner[i] = s3_fiber_self();
        return c;
    }
    return NULL;
}

svc_conn_t *svc_conn_take(void)
{
    if (!head()) {
        svc_conn_t *c = grab();
        if (c)
            return c;
    }
    const s3_fiber_t *self = s3_fiber_self();
    prune();
    if (!self || holds(self) || queued == SVC_ROOM_QUEUE) {
        ++stats.refused;
        return NULL;
    }
    queue[queued++] = self;
    ++stats.waited;
    /* Cast away const for the callback's argument only; first() reads it. */
    bool ready = s3_fiber_park(first, (void *)(uintptr_t)self, SVC_ROOM_WAIT);
    leave(self);
    /* Nothing ran between the scheduler's test and this resume. */
    svc_conn_t *c = ready ? grab() : NULL;
    if (!c)
        ++stats.refused;
    return c;
}

void svc_conn_give(svc_conn_t *c)
{
    if (!c)
        return;
    svc_conn_close(c);
    vault_wipe(c, sizeof *c);
    for (unsigned i = 0; i < SVC_CONNECTIONS; ++i)
        if (c == &pool[i])
            owner[i] = NULL;
}

svc_room_stats_t svc_room_stats(void)
{
    svc_room_stats_t s = stats;
    s.used = 0;
    for (unsigned i = 0; i < SVC_CONNECTIONS; ++i)
        s.used += pool[i].used;
    s.waiting = 0;
    for (unsigned i = 0; i < queued; ++i)
        s.waiting += !gone(queue[i]);
    return s;
}
