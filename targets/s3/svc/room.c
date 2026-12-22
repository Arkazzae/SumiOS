/* The service room: the static connections and stacks, and leases on
 * the memory an owner lends. See room.h. */
#include "room.h"
#include "transport.h"
#include <string.h>
#include "../vault.h"

/* A connection is read and written only while its used flag is set, so
 * the flag is kept outside it. */
static svc_conn_t pool[SVC_CONNECTIONS];
static bool used[SVC_CONNECTIONS];
/* The fiber that took each connection, NULL outside a fiber. */
static const s3_fiber_t *owner[SVC_CONNECTIONS];
/* Apart from the task control blocks, so an overflow past a canary
 * cannot reach the fiber the check reads. */
static uint8_t stacks[SVC_ROOM_STACKS][SVC_TASK_STACK] __attribute__((aligned(16)));
/* Fibers waiting for a connection, first come first. */
static const s3_fiber_t *queue[SVC_ROOM_QUEUE];
static unsigned queued;
static svc_room_stats_t stats;

#ifdef S3_IDLE_TEST
#include "../tests/idle.h"
__attribute__((constructor)) static void idle_at_start(void) { s3_idle(pool, sizeof pool); }
#else
#define s3_idle(at, size) ((void)0)
#define s3_busy(at, size) ((void)0)
#define s3_wiped(at, size) ((void)0)
#endif

uint8_t *svc_room_stack(unsigned index)
{
    return index < SVC_ROOM_STACKS ? stacks[index] : NULL;
}

/* A fiber that broke or ended can no longer give back or wait. */
static bool gone(const s3_fiber_t *f)
{
    return f && (f->state == S3_FIBER_BROKEN || f->state == S3_FIBER_DONE ||
                 f->state == S3_FIBER_IDLE);
}

static bool spare(unsigned i)
{
    return !used[i] || gone(owner[i]);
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
        if (used[i] && owner[i] == f)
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
    s3_wiped(c, sizeof *c);
    s3_idle(c, sizeof *c);
    used[i] = false;
    owner[i] = NULL;
    ++stats.reclaimed;
}

static svc_conn_t *grab(void)
{
    for (unsigned i = 0; i < SVC_CONNECTIONS; ++i) {
        if (!spare(i))
            continue;
        if (used[i])
            reclaim(i);
        svc_conn_t *c = &pool[i];
        s3_busy(c, sizeof *c);
        memset(c, 0, sizeof *c);
        used[i] = true;
        c->tcp = -1;
        c->timeout = 9000;
        owner[i] = s3_fiber_self();
        return c;
    }
    return NULL;
}

/* The connections a fiber left behind go back when it ends. Reached
 * through a pointer that only svc_conn_take sets, so an image that never
 * takes a connection links neither this nor the pool. */
static void drop_connections(const s3_fiber_t *f)
{
    for (unsigned i = 0; i < SVC_CONNECTIONS; ++i)
        if (used[i] && owner[i] == f)
            reclaim(i);
}

static void (*forget_connections)(const s3_fiber_t *);

svc_conn_t *svc_conn_take(void)
{
    forget_connections = drop_connections;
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
        if (c == &pool[i]) {
            s3_wiped(c, sizeof *c);
            s3_idle(c, sizeof *c);
            used[i] = false;
            owner[i] = NULL;
        }
}

/* ---- Lent memory ---------------------------------------------------------- */

enum { ALIGN = 16 };

typedef struct {
    uint8_t *at;
    size_t size;
    const s3_fiber_t *holder;
} lease_t;

static struct {
    uint8_t *base;
    size_t size;
    bool recalling;
    lease_t leases[SVC_ROOM_LEASES];
} lent;

static void drop(lease_t *l)
{
    *l = (lease_t){0};
}

/* One that its fiber did not return, so what it registered is still open. */
static void take_back(lease_t *l)
{
    svc_sockets_forget(l->at, l->size);
    drop(l);
}

/* Leases of fibers that ended or broke go back. */
static void tidy(void)
{
    for (unsigned i = 0; i < SVC_ROOM_LEASES; ++i)
        if (lent.leases[i].at && gone(lent.leases[i].holder))
            take_back(&lent.leases[i]);
}

static bool overlaps(const uint8_t *at, size_t size)
{
    for (unsigned i = 0; i < SVC_ROOM_LEASES; ++i) {
        const lease_t *l = &lent.leases[i];
        if (l->at && at < l->at + l->size && l->at < at + size)
            return true;
    }
    return false;
}

void svc_room_lend(void *base, size_t size)
{
    if (lent.base || lent.recalling || !base)
        return;
    /* Keep only whole aligned pieces. */
    uintptr_t from = ((uintptr_t)base + ALIGN - 1) & ~(uintptr_t)(ALIGN - 1);
    uintptr_t to = ((uintptr_t)base + size) & ~(uintptr_t)(ALIGN - 1);
    if (to <= from)
        return;
    lent.base = (uint8_t *)from;
    lent.size = to - from;
}

static void *take(const s3_fiber_t *holder, size_t size)
{
    if (!lent.base || lent.recalling || !size || size > lent.size)
        return NULL;
    tidy();
    size = (size + ALIGN - 1) & ~(size_t)(ALIGN - 1);
    lease_t *slot = NULL;
    for (unsigned i = 0; i < SVC_ROOM_LEASES && !slot; ++i)
        if (!lent.leases[i].at)
            slot = &lent.leases[i];
    if (!slot)
        return NULL;
    /* Highest fit: below the top or below the start of another lease. */
    uint8_t *best = NULL;
    for (unsigned i = 0; i <= SVC_ROOM_LEASES; ++i) {
        uint8_t *end = i < SVC_ROOM_LEASES ? lent.leases[i].at : lent.base + lent.size;
        if (!end || (size_t)(end - lent.base) < size)
            continue;
        uint8_t *at = end - size;
        if ((!best || at > best) && !overlaps(at, size))
            best = at;
    }
    if (!best)
        return NULL;
    *slot = (lease_t){best, size, holder};
    return best;
}

void *svc_room_lease(const s3_fiber_t *holder, size_t size)
{
    return holder ? take(holder, size) : NULL;
}

void *svc_room_borrow(size_t size)
{
    return svc_room_lease(s3_fiber_self(), size);
}

/* No holder: nothing can cancel it, so a recall that found one would
 * keep the page withheld. Its caller gives it back before returning. */
void *svc_room_scratch(size_t size)
{
    return s3_fiber_self() ? NULL : take(NULL, size);
}

void svc_room_return(void *p)
{
    if (!p)
        return;
    for (unsigned i = 0; i < SVC_ROOM_LEASES; ++i)
        if (lent.leases[i].at == p)
            drop(&lent.leases[i]);
}

void svc_room_forget(const s3_fiber_t *f)
{
    if (!f)
        return;
    for (unsigned i = 0; i < SVC_ROOM_LEASES; ++i)
        if (lent.leases[i].at && lent.leases[i].holder == f)
            take_back(&lent.leases[i]);
    if (forget_connections)
        forget_connections(f);
    leave(f);
}

static unsigned out(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < SVC_ROOM_LEASES; ++i)
        n += lent.leases[i].at != NULL;
    return n;
}

bool svc_room_recall(void)
{
    if (s3_fiber_self())
        return false;
    if (!lent.base)
        return true;
    lent.recalling = true;
    for (unsigned round = 0; round < SVC_ROOM_RECALL_STEPS; ++round) {
        tidy();
        if (!out())
            break;
        for (unsigned i = 0; i < SVC_ROOM_LEASES; ++i) {
            /* The cast is the fiber API's; the room only cancels and steps. */
            s3_fiber_t *f = (s3_fiber_t *)(uintptr_t)lent.leases[i].holder;
            if (!lent.leases[i].at || !f)
                continue;
            s3_fiber_cancel(f);
            /* A cancelled fiber's waits end at once; its own time is enough. */
            s3_fiber_step(f, f->now);
        }
    }
    tidy();
    if (out())
        return false;
    /* A stack lease's fiber is gone too, so nothing points in here now. */
    lent.base = NULL;
    lent.size = 0;
    lent.recalling = false;
    return true;
}

svc_room_stats_t svc_room_stats(void)
{
    svc_room_stats_t s = stats;
    s.lent = lent.base ? lent.size : 0;
    s.leases = 0;
    s.borrowed = 0;
    for (unsigned i = 0; i < SVC_ROOM_LEASES; ++i)
        if (lent.leases[i].at) {
            ++s.leases;
            s.borrowed += lent.leases[i].size;
        }
    s.used = 0;
    for (unsigned i = 0; i < SVC_CONNECTIONS; ++i)
        s.used += used[i];
    s.waiting = 0;
    for (unsigned i = 0; i < queued; ++i)
        s.waiting += !gone(queue[i]);
    return s;
}
