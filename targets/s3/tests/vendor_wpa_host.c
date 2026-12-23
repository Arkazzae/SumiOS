#include "vendor_wpa_host.h"
#include "../vendor/heap.h"
#include "../vendor/kernel.h"
#include "../vendor/osi.h"
#include <stdlib.h>
#include <string.h>

wpa_heap_t wpa_heap;
unsigned wpa_heap_fails;
bool wpa_random_stuck;

/* In front of each block, as wide as the strictest alignment. */
typedef union {
    size_t size;
    max_align_t align;
} head_t;

static size_t cost(size_t size)
{
    size = (size + 3) / 4 * 4 + 4;
    return size < 16 ? 16 : size;
}

void *vk_malloc(size_t size)
{
    if (wpa_heap_fails && !--wpa_heap_fails)
        return NULL;
    head_t *h = malloc(sizeof *h + size);
    if (!h)
        abort();
    h->size = size;
    /* Whoever forgets to clear it sees this. */
    memset(h + 1, 0xa5, size);
    wpa_heap.used += cost(size);
    ++wpa_heap.blocks;
    if (wpa_heap.used > wpa_heap.peak)
        wpa_heap.peak = wpa_heap.used;
    return h + 1;
}

void *vk_calloc(size_t n, size_t size)
{
    void *p = vk_malloc(n * size);
    if (p)
        memset(p, 0, n * size);
    return p;
}

void vk_free(void *p)
{
    if (!p)
        return;
    head_t *h = (head_t *)p - 1;
    wpa_heap.used -= cost(h->size);
    --wpa_heap.blocks;
    free(h);
}

void *vk_realloc(void *p, size_t size)
{
    void *q = vk_malloc(size);
    if (p && q) {
        size_t old = ((head_t *)p - 1)->size;
        memcpy(q, p, old < size ? old : size);
        vk_free(p);
    }
    return q;
}

/* Time. It starts late, so that nothing takes 0 for a time. */
static uint64_t now = 5000000;
uint64_t vk_now(void) { return now; }
uint32_t vk_port_cycles(void)
{
    static uint32_t cycles = UINT32_MAX - 1000;
    return cycles += 100;
}
void vk_sleep(uint32_t ms) { now += (uint64_t)ms * 1000; }

static uint64_t state = 1;
void wpa_random_seed(uint64_t seed) { state = seed; }

/* SplitMix64 (Steele, Lea and Flood, 2014). Never for real keys. */
uint32_t vo_port_random(void)
{
    if (wpa_random_stuck)
        return 0x5a5a5a5a;
    uint64_t z = state += 0x9e3779b97f4a7c15u;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9u;
    z = (z ^ z >> 27) * 0x94d049bb133111ebu;
    return (uint32_t)(z ^ z >> 31);
}

/* One bit of an event group is all that vendor/wpa/join.c needs. Nobody can
 * wait here: the test moves the time between two calls. */
uint32_t vk_events_set(vk_events_t *e, uint32_t bits) { return e->bits |= bits; }
uint32_t vk_events_clear(vk_events_t *e, uint32_t bits)
{
    uint32_t old = e->bits;
    e->bits &= ~bits;
    return old;
}
uint32_t vk_events_wait(vk_events_t *e, uint32_t bits, bool clear, bool all, uint32_t ms)
{
    (void)all;
    (void)ms;
    return clear ? vk_events_clear(e, bits) : e->bits;
}

/* Timers, in the caller's own structures. */
static vk_timer_t *timers;

static void disarm(void *t)
{
    for (vk_timer_t **p = &timers; *p; p = &(*p)->next)
        if (*p == t) {
            *p = (*p)->next;
            break;
        }
}

static void setfn(void *t, void *fn, void *arg)
{
    disarm(t);
    ((vk_timer_t *)t)->fn = (void (*)(void *))fn;
    ((vk_timer_t *)t)->arg = arg;
}

static void arm(void *t, uint32_t ms, bool repeat)
{
    if (repeat)
        abort();
    disarm(t);
    vk_timer_t *timer = t;
    /* The kernel counts further. The supplicant asks again when it is early. */
    timer->expire = (uint32_t)(now / 1000) + (ms < 1u << 30 ? ms : 1u << 30);
    timer->next = timers;
    timers = timer;
}

void wpa_spend(uint32_t ms)
{
    uint64_t end = now + (uint64_t)ms * 1000;
    for (;;) {
        vk_timer_t *first = NULL;
        for (vk_timer_t *t = timers; t; t = t->next)
            if ((int32_t)(t->expire - (uint32_t)(end / 1000)) <= 0 &&
                (!first || (int32_t)(t->expire - first->expire) < 0))
                first = t;
        if (!first)
            break;
        if ((int32_t)(first->expire - (uint32_t)(now / 1000)) > 0)
            now += (uint64_t)(first->expire - (uint32_t)(now / 1000)) * 1000;
        disarm(first);
        first->fn(first->arg);
    }
    if (now < end)
        now = end;
}

/* One task, so a lock only has to be given back as often as it is taken. */
static void *lock_new(void) { return vk_calloc(1, sizeof(int)); }
static int32_t lock(void *m) { ++*(int *)m; return 1; }
static int32_t unlock(void *m)
{
    if (--*(int *)m < 0)
        abort();
    return 1;
}
static void lock_drop(void *m)
{
    if (*(int *)m)
        abort();
    vk_free(m);
}
static void *semaphore(uint32_t max, uint32_t init)
{
    (void)max;
    (void)init;
    return lock_new();
}

wa_osi_t vo_osi = {
    .recursive_mutex_create = lock_new,
    .mutex_create = lock_new,
    .mutex_delete = lock_drop,
    .mutex_lock = lock,
    .mutex_unlock = unlock,
    .semphr_create = semaphore,
    .semphr_delete = lock_drop,
    .timer_setfn = setfn,
    .timer_arm = arm,
    .timer_disarm = disarm,
    .timer_done = disarm,
};
