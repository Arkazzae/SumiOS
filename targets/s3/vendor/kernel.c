#include "kernel.h"
#include <string.h>

enum { FREE, READY, WAITING, ENDED };
enum { NOTHING, TIME, SEND, RECEIVE, LOCK, EVENT };
enum {
    LONGEST = 1u << 30,         /* us that fit into one step of a timer */
    STEPS = 1u << 31,           /* in `period`: steps left of a single wait */
    ALARM_MOST = 4000000,       /* us: the cycle counter must not wrap twice */
    PATTERN = 0xa5,
};

static struct {
    vk_task_t *tasks, *running, *timing;
    vk_timer_t *timers;
    void *(*take)(size_t);
    void (*give)(void *);
    uint32_t mhz, cycles, saved, turn;
    unsigned nested;
    bool started;
    vk_facts_t facts;
} k;

void vk_enter(void)
{
    uint32_t old = vk_port_mask();
    if (!k.nested++)
        k.saved = old;
}

void vk_leave(void)
{
    if (!--k.nested)
        vk_port_unmask(k.saved);
}

/* All below is called with the interrupts masked unless it says otherwise. */

static uint64_t now(void)
{
    uint32_t us = (vk_port_cycles() - k.cycles) / k.mhz;
    k.cycles += us * k.mhz;
    return k.facts.us += us;
}

uint64_t vk_now(void)
{
    vk_enter();
    uint64_t us = now();
    vk_leave();
    return us;
}

static bool before(const vk_task_t *a, const vk_task_t *b)
{
    return !b || a->priority > b->priority ||
           (a->priority == b->priority && (int32_t)(a->turn - b->turn) < 0);
}

static vk_task_t *best(void)
{
    vk_task_t *found = NULL;
    for (vk_task_t *t = k.tasks; t; t = t->next)
        if (t->state == READY && before(t, found))
            found = t;
    return found;
}

static vk_task_t *waiter(const void *object, unsigned why)
{
    vk_task_t *found = NULL;
    for (vk_task_t *t = k.tasks; t; t = t->next)
        if (t->state == WAITING && t->object == object && t->why == why && before(t, found))
            found = t;
    return found;
}

static void changed(void)
{
    if (k.started && best() != k.running)
        vk_port_pend();
}

static void next_alarm(void)
{
    uint64_t at = now(), first = at + ALARM_MOST;
    for (vk_task_t *t = k.tasks; t; t = t->next)
        if (t->state == WAITING && t->timed && t->wake < first)
            first = t->wake;
    vk_port_alarm(first > at ? (uint32_t)(first - at) * k.mhz : 0);
}

static void wake(vk_task_t *t, bool ok)
{
    t->state = READY;
    t->ok = ok;
    t->object = NULL;
    t->why = NOTHING;
    t->turn = ++k.turn;
}

bool vk_may_wait(void)
{
    return k.started && !*(volatile unsigned *)&k.nested && !vk_port_inside();
}

/* The same from in here, where one vk_enter is ours. */
static bool may_wait(void)
{
    if (k.started && k.nested == 1 && !vk_port_inside())
        return true;
    ++k.facts.misused;
    return false;
}

/* Until somebody calls wake(). True unless the time ran out. */
static bool wait(const void *object, unsigned why, uint32_t ms)
{
    vk_task_t *self = k.running;
    self->object = object;
    self->why = why;
    self->timed = ms != VK_FOREVER;
    self->turn = ++k.turn;
    if (self->timed)
        self->wake = now() + (uint64_t)ms * 1000;
    self->state = WAITING;
    if (self->timed)
        next_alarm();
    do {
        vk_port_pend();
        vk_leave();             /* here others run */
        vk_enter();
    } while (*(volatile uint8_t *)&self->state == WAITING);
    return self->ok;
}

static void settle(vk_task_t *t);
static void release(vk_mutex_t *m);

void vk_alarm(void)
{
    uint64_t at = now();
    for (;;) {
        vk_task_t *first = NULL;
        for (vk_task_t *t = k.tasks; t; t = t->next)
            if (t->state == WAITING && t->timed && t->wake <= at &&
                (!first || t->wake < first->wake ||
                 (t->wake == first->wake && (int32_t)(t->turn - first->turn) < 0)))
                first = t;
        if (!first)
            break;
        const vk_mutex_t *m = first->why == LOCK ? first->object : NULL;
        wake(first, false);
        if (m && m->owner)
            settle(m->owner);   /* it no longer has this one's priority */
    }
    next_alarm();
    changed();
}

/* ---- Tasks */

void vk_init(uint32_t cycles_per_us, void *(*take)(size_t), void (*give)(void *))
{
    memset(&k, 0, sizeof k);
    k.mhz = cycles_per_us;
    k.take = take;
    k.give = give;
    k.cycles = vk_port_cycles();
}

static uint32_t untouched(const vk_task_t *t)
{
    uint32_t n = 0;
    while (n < t->size && t->stack[n] == PATTERN)
        ++n;
    return n > VK_GUARD ? n - VK_GUARD : 0;
}

static bool intact(const vk_task_t *t)
{
    for (unsigned i = 0; i < VK_GUARD; ++i)
        if (t->stack[i] != PATTERN)
            return false;
    return true;
}

static vk_task_t *start(vk_task_t **handle, void (*fn)(void *), const char *name, uint32_t size,
                        void *arg, unsigned priority)
{
    size = (size + 15) & ~15u;
    /* The stack starts at 16 bytes, whatever the memory does. */
    size_t head = (sizeof(vk_task_t) + 15) & ~(size_t)15;
    uint8_t *block = k.take(head + size + 16);
    if (!block)
        return NULL;
    vk_task_t *t = (vk_task_t *)block;
    memset(t, 0, sizeof *t);
    t->stack = (uint8_t *)(((uintptr_t)block + head + 15) & ~(uintptr_t)15);
    t->size = size;
    memset(t->stack, PATTERN, size);
    t->fn = fn;
    t->arg = arg;
    t->name = name ? name : "";
    t->base = t->priority = (uint8_t)priority;
    t->state = READY;
    t->signal.room = 1;
    if (handle)
        *handle = t;
    vk_port_prepare(t);
    vk_enter();
    t->turn = ++k.turn;
    t->next = k.tasks;
    k.tasks = t;
    ++k.facts.tasks;
    changed();
    vk_leave();
    return t;
}

vk_task_t *vk_task_start(void (*fn)(void *), const char *name, uint32_t size, void *arg,
                         unsigned priority)
{
    if (!fn || size < VK_STACK_LEAST || priority >= VK_PRIORITIES)
        return NULL;
    return start(NULL, fn, name, size, arg, priority ? priority : 1);
}

bool vk_task_start_as(vk_task_t **handle, void (*fn)(void *), const char *name, uint32_t size,
                      void *arg, unsigned priority)
{
    if (!fn || size < VK_STACK_LEAST || priority >= VK_PRIORITIES)
        return false;
    return start(handle, fn, name, size, arg, priority ? priority : 1) != NULL;
}

static void forget(vk_task_t *t)
{
    vk_task_t **at = &k.tasks;
    while (*at && *at != t)
        at = &(*at)->next;
    if (!*at)
        return;
    *at = t->next;
    --k.facts.tasks;
    k.give(t);
}

void vk_task_end(vk_task_t *t)
{
    vk_enter();
    if (!t)
        t = k.running;
    while (t->held)
        release(t->held);
    if (t == k.running) {
        /* Its stack is in use until the switch, which forgets it. */
        t->state = ENDED;
        do {
            vk_port_pend();
            vk_leave();
            vk_enter();
        } while (true);
    }
    const vk_mutex_t *m = t->state == WAITING && t->why == LOCK ? t->object : NULL;
    t->state = ENDED;
    forget(t);
    if (m && m->owner)
        settle(m->owner);
    changed();
    vk_leave();
}

void vk_task_main(void)
{
    vk_task_t *t = k.running;
    t->fn(t->arg);
    vk_task_end(NULL);
    __builtin_unreachable();
}

void *vk_switch(void *sp)
{
    vk_task_t *old = k.running;
    if (old) {
        old->sp = sp;
        if (!intact(old)) {
            k.facts.broken = old->name;
            vk_port_broken(old);
        }
    }
    vk_task_t *t = best();
    if (t != old) {
        ++k.facts.switches;
        k.running = t;
        if (old && old->state == ENDED)
            forget(old);
    }
    return t->sp;
}

static void idle(void *unused)
{
    (void)unused;
    for (;;) {
        ++*(volatile uint32_t *)&k.facts.idle;
        vk_port_idle();
    }
}

static void timing(void *unused);

void vk_run(void)
{
    start(NULL, idle, "idle", VK_IDLE_STACK, NULL, 0);
    k.timing = start(NULL, timing, "timers", VK_TIMER_STACK, NULL, VK_TIMERS);
    vk_enter();
    k.started = true;
    k.running = NULL;
    next_alarm();
    void *sp = vk_switch(NULL);
    k.nested = 0;               /* the first task starts with nothing masked */
    vk_port_begin(sp);
}

vk_task_t *vk_task_self(void)
{
    return k.running;
}

vk_queue_t *vk_task_signal(void)
{
    return &k.running->signal;
}

void vk_sleep(uint32_t ms)
{
    if (!ms) {
        vk_yield();
        return;
    }
    vk_enter();
    if (may_wait())
        wait(k.running, TIME, ms);
    vk_leave();
}

void vk_yield(void)
{
    vk_enter();
    if (k.running && !vk_port_inside()) {
        k.running->turn = ++k.turn;
        changed();
    }
    vk_leave();
}

void vk_facts(vk_facts_t *out)
{
    vk_enter();
    now();
    *out = k.facts;
    out->least_free = UINT32_MAX;
    for (vk_task_t *t = k.tasks; t; t = t->next) {
        uint32_t left = untouched(t);
        if (left < out->least_free)
            out->least_free = left;
    }
    vk_leave();
}

bool vk_look(unsigned i, vk_look_t *out)
{
    static const char *const does[] = {
        [NOTHING] = "ready", [TIME] = "sleeps", [SEND] = "sends", [RECEIVE] = "receives",
        [LOCK] = "locks", [EVENT] = "events",
    };
    vk_enter();
    vk_task_t *t = k.tasks;
    while (t && i--)
        t = t->next;
    if (t) {
        bool waits = t->state == WAITING;
        const vk_task_t *owner = waits && t->why == LOCK ? ((const vk_mutex_t *)t->object)->owner : NULL;
        *out = (vk_look_t){
            .name = t->name,
            .does = t == k.running ? "runs" : does[waits ? t->why : NOTHING],
            .object = waits ? t->object : NULL,
            .owner = owner ? owner->name : NULL,
            .sp = t->sp,
            .free = untouched(t),
            .priority = t->base,
            .timed = waits && t->timed,
        };
    }
    vk_leave();
    return t;
}

/* ---- Queues and semaphores */

void vk_queue_init(vk_queue_t *q, void *data, uint32_t item, uint32_t room, uint32_t count)
{
    *q = (vk_queue_t){.item = item, .room = room, .count = count, .data = data};
}

static void copy(void *to, const void *from, uint32_t n)
{
    if (n && to && from)
        memcpy(to, from, n);
}

static void put(vk_queue_t *q, const void *item, bool front)
{
    if (q->item) {
        uint32_t at = q->head + q->count;
        if (front)
            at = q->head = q->head ? q->head - 1 : q->room - 1;
        copy(q->data + (at >= q->room ? at - q->room : at) * q->item, item, q->item);
    }
    ++q->count;
}

bool vk_send(vk_queue_t *q, const void *item, int where, uint32_t ms)
{
    bool sent = true;
    vk_enter();
    vk_task_t *w = waiter(q, RECEIVE);
    if (w) {
        copy(w->item, item, q->item);
        wake(w, true);
        changed();
    } else if (q->count < q->room) {
        put(q, item, where == VK_FRONT);
    } else if (where == VK_OVERWRITE) {
        q->count = q->head = 0;
        put(q, item, false);
    } else if (!ms || !may_wait()) {
        sent = false;
    } else {
        k.running->item = (void *)(uintptr_t)item;
        k.running->front = where == VK_FRONT;
        sent = wait(q, SEND, ms);
    }
    vk_leave();
    return sent;
}

bool vk_receive(vk_queue_t *q, void *item, uint32_t ms)
{
    bool got = true;
    vk_enter();
    if (q->count) {
        if (q->item) {
            copy(item, q->data + q->head * q->item, q->item);
            if (++q->head == q->room)
                q->head = 0;
        }
        --q->count;
        vk_task_t *w = waiter(q, SEND);
        if (w) {
            put(q, w->item, w->front);
            wake(w, true);
            changed();
        }
    } else if (!ms || !may_wait()) {
        got = false;
    } else {
        k.running->item = item;
        got = wait(q, RECEIVE, ms);
    }
    vk_leave();
    return got;
}

uint32_t vk_waiting(const vk_queue_t *q)
{
    return *(const volatile uint32_t *)&q->count;
}

void vk_drop(const void *object)
{
    vk_enter();
    for (vk_task_t *t = k.tasks; t; t = t->next)
        if (t->state == WAITING && t->object == object)
            wake(t, false);
    changed();
    vk_leave();
}

/* ---- Mutexes */

void vk_mutex_init(vk_mutex_t *m)
{
    *m = (vk_mutex_t){0};
}

/* Give the task the priority it should have now, and so on along the chain
 * of owners that it waits for. */
static void settle(vk_task_t *t)
{
    for (unsigned chain = 0; t && chain < 8; ++chain) {
        uint8_t priority = t->base;
        for (vk_mutex_t *m = t->held; m; m = m->next) {
            const vk_task_t *w = waiter(m, LOCK);
            if (w && w->priority > priority)
                priority = w->priority;
        }
        if (priority == t->priority)
            return;
        t->priority = priority;
        t = t->state == WAITING && t->why == LOCK ? ((const vk_mutex_t *)t->object)->owner : NULL;
    }
}

static void own(vk_mutex_t *m, vk_task_t *t)
{
    m->owner = t;
    m->depth = 1;
    m->next = t->held;
    t->held = m;
}

/* The owner lets go, and the highest waiter has it at once. */
static void release(vk_mutex_t *m)
{
    vk_mutex_t **at = &m->owner->held;
    while (*at != m)
        at = &(*at)->next;
    *at = m->next;
    m->owner = NULL;
    vk_task_t *w = waiter(m, LOCK);
    if (w) {
        own(m, w);
        wake(w, true);
    }
}

bool vk_lock(vk_mutex_t *m, uint32_t ms)
{
    bool locked = true;
    vk_enter();
    vk_task_t *self = k.running;
    if (vk_port_inside() || !self) {
        ++k.facts.misused;
        locked = false;
    } else if (m->owner == self) {
        ++m->depth;
    } else if (!m->owner) {
        own(m, self);
    } else if (!ms || !may_wait()) {
        locked = false;
    } else {
        /* The owner has to have the priority before this task leaves the CPU,
         * and this task has to be a waiter before settle() looks. */
        self->object = m;
        self->why = LOCK;
        self->state = WAITING;
        settle(m->owner);
        locked = wait(m, LOCK, ms);
    }
    vk_leave();
    return locked;
}

bool vk_unlock(vk_mutex_t *m)
{
    vk_enter();
    vk_task_t *self = k.running;
    bool mine = !vk_port_inside() && self && m->owner == self;
    if (!mine) {
        ++k.facts.misused;
    } else if (!--m->depth) {
        release(m);
        settle(self);
        changed();
    }
    vk_leave();
    return mine;
}

void vk_mutex_drop(vk_mutex_t *m)
{
    vk_enter();
    vk_drop(m);
    vk_task_t *owner = m->owner;
    if (owner) {
        release(m);
        settle(owner);
        changed();
    }
    vk_leave();
}

/* ---- Event groups */

static bool fits(uint32_t want, bool all, uint32_t bits)
{
    return all ? (bits & want) == want : (bits & want) != 0;
}

uint32_t vk_events_set(vk_events_t *e, uint32_t bits)
{
    vk_enter();
    e->bits |= bits;
    uint32_t before_clear = e->bits, clear = 0;
    for (;;) {
        vk_task_t *w = NULL;
        for (vk_task_t *t = k.tasks; t; t = t->next)
            if (t->state == WAITING && t->object == e && fits(t->bits, t->all, before_clear) &&
                before(t, w))
                w = t;
        if (!w)
            break;
        if (w->clear)
            clear |= w->bits;
        w->bits = before_clear;
        wake(w, true);
    }
    e->bits &= ~clear;
    uint32_t left = e->bits;
    changed();
    vk_leave();
    return left;
}

uint32_t vk_events_clear(vk_events_t *e, uint32_t bits)
{
    vk_enter();
    uint32_t old = e->bits;
    e->bits &= ~bits;
    vk_leave();
    return old;
}

uint32_t vk_events_wait(vk_events_t *e, uint32_t bits, bool clear, bool all, uint32_t ms)
{
    vk_enter();
    vk_task_t *self = k.running;
    uint32_t seen = e->bits;
    if (fits(bits, all, seen)) {
        if (clear)
            e->bits &= ~bits;
    } else if (ms && may_wait()) {
        self->bits = bits;
        self->all = all;
        self->clear = clear;
        seen = wait(e, EVENT, ms) ? self->bits : e->bits;
    }
    vk_leave();
    return seen;
}

/* ---- Timers */

static bool unlink_timer(vk_timer_t *t)
{
    for (vk_timer_t **at = &k.timers; *at; at = &(*at)->next)
        if (*at == t) {
            *at = t->next;
            return true;
        }
    return false;
}

static void link_timer(vk_timer_t *t, uint32_t at, uint32_t us)
{
    t->expire = at + us;
    vk_timer_t **slot = &k.timers;
    while (*slot && (int32_t)((*slot)->expire - at) <= (int32_t)us)
        slot = &(*slot)->next;
    t->next = *slot;
    *slot = t;
}

/* The timers' task sleeps until the first one, or for good without any. */
static void retime(void)
{
    vk_task_t *t = k.timing;
    if (!t || t->state != WAITING)
        return;
    t->timed = k.timers != NULL;
    if (t->timed) {
        uint64_t at = now();
        int32_t left = (int32_t)(k.timers->expire - (uint32_t)at);
        t->wake = left > 0 ? at + (uint32_t)left : at;
    }
    next_alarm();
}

void vk_timer_stop(vk_timer_t *t)
{
    vk_enter();
    unlink_timer(t);
    vk_leave();
}

void vk_timer_set(vk_timer_t *t, void (*fn)(void *), void *arg)
{
    vk_enter();
    unlink_timer(t);
    *t = (vk_timer_t){.fn = fn, .arg = arg};
    vk_leave();
}

void vk_timer_arm(vk_timer_t *t, uint64_t us, bool repeat)
{
    vk_enter();
    unlink_timer(t);
    if (t->fn) {
        uint32_t first = us > LONGEST ? LONGEST : (uint32_t)us;
        if (repeat)
            t->period = first ? first : 1;
        else
            t->period = us > first ? STEPS | (uint32_t)((us - 1) / LONGEST) : 0;
        if (t->period & STEPS)
            first = (uint32_t)(us - (uint64_t)(t->period & ~STEPS) * LONGEST);
        link_timer(t, (uint32_t)now(), first);
        if (k.timers == t)
            retime();
    }
    vk_leave();
}

static void timing(void *unused)
{
    (void)unused;
    vk_enter();
    for (;;) {
        vk_timer_t *t = k.timers;
        uint32_t at = (uint32_t)now();
        if (!t || (int32_t)(t->expire - at) > 0) {
            /* wait() arms from ms; retime() then sets the real moment. */
            vk_task_t *self = k.running;
            self->object = &k.timers;
            self->why = TIME;
            self->turn = ++k.turn;
            self->state = WAITING;
            retime();
            while (*(volatile uint8_t *)&self->state == WAITING) {
                vk_port_pend();
                vk_leave();
                vk_enter();
            }
            continue;
        }
        k.timers = t->next;
        if (t->period & STEPS) {
            uint32_t left = t->period & ~STEPS;
            t->period = left > 1 ? STEPS | (left - 1) : 0;
            link_timer(t, t->expire, LONGEST);
            continue;
        }
        if (t->period) {
            uint32_t due = t->expire + t->period;
            /* One that fell behind starts again from now. */
            if ((int32_t)(due - at) > 0)
                link_timer(t, at, due - at);
            else
                link_timer(t, at, t->period);
        }
        void (*fn)(void *) = t->fn;
        void *arg = t->arg;
        vk_leave();
        fn(arg);
        vk_enter();
    }
}
