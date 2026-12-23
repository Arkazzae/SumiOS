/* The kernel under a closed radio driver (vendor/kernel.c) and its heap, on a
 * model of one CPU. Every rule in kernel.h has a test here that fails without
 * it; vendor_mutants.py breaks them one by one. */
#include "vendor_host.h"
#include "../vendor/heap.h"
#include "../../../tests/test.h"
#include <string.h>

static uint8_t memory[400000];
static char trace[256];
static unsigned traced;

static void mark(char c)
{
    if (traced < sizeof trace - 1)
        trace[traced++] = c;
    trace[traced] = 0;
}

#define TRACE(want)                                                     \
    do {                                                                \
        if (strcmp(trace, want))                                        \
            printf("%s:%d: %s, want %s\n", __FILE__, __LINE__, trace, want), ++test_failures; \
        traced = 0;                                                     \
        trace[0] = 0;                                                   \
    } while (0)

static vk_facts_t facts(void)
{
    vk_facts_t f;
    vk_facts(&f);
    return f;
}

/* Runs `test` as a task of priority 10 on a new machine. */
static void (*subject)(void);
static uint32_t used_before;

static uint32_t used(void)
{
    vk_heap_facts_t f;
    vk_heap_facts(&f);
    return f.used;
}

static void main_task(void *unused)
{
    (void)unused;
    used_before = used();
    subject();
    vk_sleep(1);
    CHECK(vk_heap_check());
    vendor_host_end();
}

static void run_from(void (*test)(void), uint32_t cycles, unsigned misused)
{
    vendor_host_start(cycles);
    vk_heap_init();
    CHECK(vk_heap_add(memory, sizeof memory));
    vk_init(VENDOR_MHZ, vk_malloc, vk_free);
    subject = test;
    traced = 0;
    trace[0] = 0;
    CHECK(vk_task_start(main_task, "test", 4096, NULL, 10));
    vendor_host_run();
    CHECK_EQ(facts().misused, misused);
    CHECK(!vendor_host_masked());
}

static void run(void (*test)(void), unsigned misused)
{
    run_from(test, 1000, misused);
}

static vk_queue_t gate, other;
static vk_mutex_t first, second;
static vk_events_t events;

static void once(void *name)
{
    mark(*(const char *)name);
}

/* ---- Tasks and priorities */

static void priorities(void)
{
    vk_task_start(once, "a", 2048, "a", 9);
    vk_task_start(once, "b", 2048, "b", 9);
    vk_task_start(once, "c", 2048, "c", 11);    /* at once */
    mark('0');
    vk_task_start(once, "d", 2048, "d", 10);    /* an equal waits its turn */
    vk_task_start(once, "e", 2048, "e", 10);
    mark('1');
    vk_yield();
    mark('2');
    vk_sleep(1);
    TRACE("c01de2ab");
}

static void take_gate(void *name)
{
    CHECK(vk_receive(&gate, NULL, VK_FOREVER));
    mark(*(const char *)name);
}

static void give(void *q)
{
    vk_send(q, NULL, VK_BACK, 0);
}

static void compute(void *name)
{
    mark(*(const char *)name);
    vendor_host_spend(100);
    mark((char)(*(const char *)name - 32));
}

static void preempted_stays_in_front(void)
{
    vk_queue_init(&gate, NULL, 0, 1, 0);
    vk_task_start(take_gate, "h", 2048, "h", 12);
    vk_task_start(compute, "a", 2048, "a", 11);
    TRACE("aA");
    vk_task_start(take_gate, "h", 2048, "h", 9);
    /* a is interrupted by h and goes on before b. */
    vk_task_start(compute, "a", 2048, "a", 9);
    vk_task_start(compute, "b", 2048, "b", 9);
    vendor_host_at(vk_now() + 50, give, &gate);
    vk_sleep(5);
    TRACE("ahAbB");
    give(&gate);
    vk_sleep(1);
}

static void ends(void)
{
    vk_queue_init(&gate, NULL, 0, 1, 0);
    uint32_t tasks = facts().tasks;
    vk_task_t *t = vk_task_start(take_gate, "w", 2048, "w", 12);
    CHECK_EQ(facts().tasks, tasks + 1);
    vk_task_end(t);
    CHECK_EQ(facts().tasks, tasks);
    give(&gate);                /* nobody waits any more */
    CHECK_EQ(vk_waiting(&gate), 1);
    for (int i = 0; i < 50; ++i)
        CHECK(vk_task_start(once, "x", 30000, "x", 12));
    CHECK_EQ(facts().tasks, tasks);
    CHECK_EQ(used(), used_before);
}

static vk_look_t looked(const char *name)
{
    vk_look_t t;
    for (unsigned i = 0; vk_look(i, &t); ++i)
        if (!strcmp(t.name, name))
            return t;
    return (vk_look_t){0};
}

static void starts(void)
{
    CHECK(!vk_task_start(once, "x", VK_STACK_LEAST - 1, "x", 5));
    CHECK(!vk_task_start(once, "x", 2048, "x", VK_PRIORITIES));
    CHECK(!vk_task_start(NULL, "x", 2048, "x", 5));
    CHECK(!vk_task_start(once, "x", 1u << 20, "x", 5)); /* no memory */
    vk_task_start(once, "z", 2048, "z", 0);     /* the idle task's place is not to be had */
    TRACE("");
    vk_sleep(1);
    TRACE("z");
    CHECK(looked("timers").priority == VK_TIMERS && looked("timers").free > 0);
    vk_look_t none;
    CHECK(!vk_look(99, &none));
}

/* What a report on a driver that hangs says of each task. */
static vk_mutex_t kept_mutex;
static vk_queue_t kept_queue;
static vk_events_t kept_events;
static void looks_lock(void *unused)
{
    (void)unused;
    vk_lock(&kept_mutex, VK_FOREVER);
    vk_unlock(&kept_mutex);
}
static void looks_receive(void *unused)
{
    (void)unused;
    vk_receive(&kept_queue, NULL, 5);
}
static void looks_events(void *unused)
{
    (void)unused;
    vk_events_wait(&kept_events, 1, true, true, VK_FOREVER);
}

static void look_tells(void)
{
    vk_mutex_init(&kept_mutex);
    vk_queue_init(&kept_queue, NULL, 0, 1, 0);
    kept_events.bits = 0;
    vk_lock(&kept_mutex, VK_FOREVER);
    vk_task_start(looks_lock, "locks it", 2048, NULL, 12);
    vk_task_start(looks_receive, "receives it", 2048, NULL, 13);
    vk_task_start(looks_events, "waits for it", 2048, NULL, 13);
    vk_look_t me = looked(vk_task_self()->name), t = looked("locks it");
    CHECK(!strcmp(me.does, "runs") && !me.object && !me.owner && !me.timed);
    CHECK(!strcmp(t.does, "locks") && t.object == &kept_mutex && !t.timed);
    CHECK(t.owner && !strcmp(t.owner, vk_task_self()->name));
    CHECK_EQ(t.priority, 12);
    CHECK_EQ(me.priority, 10);          /* its own, not what it inherits */
    t = looked("receives it");
    CHECK(!strcmp(t.does, "receives") && t.object == &kept_queue && !t.owner && t.timed);
    t = looked("waits for it");
    CHECK(!strcmp(t.does, "events") && t.object == &kept_events && !t.timed);
    CHECK(!strcmp(looked("idle").does, "ready"));
    vk_unlock(&kept_mutex);
    vk_events_set(&kept_events, 1);
    vk_sleep(6);
    CHECK(!looked("receives it").name);
}

static vk_task_t *victim;
static void overflow(void *unused)
{
    (void)unused;
    victim = vk_task_self();
    victim->stack[VK_GUARD - 1] = 0;
    vk_sleep(1);
}

static void stack_guard(void)
{
    vk_task_start(once, "x", 2048, "x", 12);
    CHECK_EQ(vendor_host_broken, 0);
    vk_task_start(overflow, "deep", 2048, NULL, 12);
    CHECK_EQ(vendor_host_broken, 1);
    CHECK(!strcmp(facts().broken, "deep"));
    vk_sleep(2);
}

/* ---- Masks */

static void high_waits(void *unused)
{
    (void)unused;
    vk_receive(&gate, NULL, VK_FOREVER);
    mark('h');
}

static void critical(void)
{
    vk_queue_init(&gate, NULL, 0, 1, 0);
    vk_task_start(high_waits, "h", 2048, NULL, 12);
    vk_enter();
    vk_enter();
    vendor_host_raise(give, &gate);
    vendor_host_spend(50);
    mark('1');
    vk_leave();
    vendor_host_spend(50);
    mark('2');                  /* the inner leave opens nothing */
    vk_leave();
    mark('3');
    TRACE("12h3");
    vk_task_start(high_waits, "h", 2048, NULL, 12);
    vk_enter();
    give(&gate);                /* a wake-up does not switch in here either */
    mark('1');
    vk_leave();
    mark('2');
    TRACE("1h2");
}

static void hold_while(void *unused)
{
    (void)unused;
    vk_lock(&first, VK_FOREVER);
    vk_receive(&gate, NULL, VK_FOREVER);
    vk_unlock(&first);
}

static bool interrupt_result;
static void waits_inside(void *q)
{
    interrupt_result = vk_receive(q, NULL, 5);
    interrupt_result |= vk_lock(&first, 5);
    vk_sleep(5);
}

static void misuse(void)
{
    vk_queue_init(&gate, NULL, 0, 1, 0);
    vk_mutex_init(&first);
    vk_enter();
    CHECK(!vk_receive(&gate, NULL, 5));         /* 1 */
    vk_leave();
    interrupt_result = true;
    vendor_host_raise(waits_inside, &gate);     /* 2, 3, 4 */
    CHECK(!interrupt_result);
    CHECK(!vk_unlock(&first));                  /* 5 */
    vk_task_t *t = vk_task_start(hold_while, "l", 2048, NULL, 12);
    CHECK(!vk_unlock(&first));                  /* 6 */
    CHECK(first.owner == t);
    give(&gate);
    CHECK_EQ(facts().misused, 6);
}

/* ---- Semaphores */

static uint64_t woke;
static bool result;
static void take_within(void *ms)
{
    result = vk_receive(&gate, NULL, (uint32_t)(uintptr_t)ms);
    woke = vk_now();
    mark(result ? 'y' : 'n');
}

static void nap(void *name)
{
    uint32_t ms = (uint32_t)('s' - *(const char *)name);
    vk_sleep(ms);
    vk_sleep(6 - ms);
    mark(*(const char *)name);
}

static void semaphores(void)
{
    vk_queue_init(&gate, NULL, 0, 2, 1);
    CHECK(vk_receive(&gate, NULL, 0));
    CHECK(!vk_receive(&gate, NULL, 0));
    CHECK(vk_send(&gate, NULL, VK_BACK, 0));
    CHECK(vk_send(&gate, NULL, VK_BACK, 0));
    CHECK(!vk_send(&gate, NULL, VK_BACK, 0));   /* its largest count */
    CHECK_EQ(vk_waiting(&gate), 2);
    CHECK(vk_receive(&gate, NULL, VK_FOREVER));
    CHECK(vk_receive(&gate, NULL, VK_FOREVER));

    uint64_t t = vk_now();
    vk_task_start(take_within, "w", 2048, (void *)7, 12);
    vk_sleep(20);
    TRACE("n");
    CHECK_EQ(woke - t, 7000);
    CHECK_EQ(vk_now() - t, 20000);
    give(&gate);                /* the one that gave up takes nothing */
    CHECK_EQ(vk_waiting(&gate), 1);
    vk_receive(&gate, NULL, 0);

    /* What is given goes to the waiter. The giver cannot take it back. */
    vk_task_start(take_within, "w", 2048, (void *)7, 9);
    vk_sleep(1);
    give(&gate);
    CHECK(!vk_receive(&gate, NULL, 0));
    TRACE("");
    vk_sleep(1);
    TRACE("y");

    /* The highest first, then the one that has waited longest. */
    vk_task_start(take_gate, "a", 2048, "a", 11);
    vk_task_start(take_gate, "b", 2048, "b", 12);
    vk_task_start(take_gate, "c", 2048, "c", 12);
    for (int i = 0; i < 3; ++i)
        give(&gate);
    TRACE("bca");

    /* Those whose time ends together go on in the order they came. */
    static char NAME[] = "pqr";
    for (int i = 0; i < 3; ++i)
        vk_task_start(nap, "n", 2048, NAME + i, 12);
    vk_sleep(7);
    TRACE("rqp");

    vk_task_t *w = vk_task_start(take_within, "w", 2048, (void *)(uintptr_t)VK_FOREVER, 12);
    CHECK(!w->timed);           /* not even after 50 days */
    vk_sleep(100000);
    TRACE("");
    vk_drop(&gate);             /* its memory goes */
    TRACE("n");
}

/* ---- Queues */

static void send_two(void *unused)
{
    (void)unused;
    int v = 5;
    CHECK(vk_send(&other, &v, VK_BACK, VK_FOREVER));
    mark('s');
    v = 6;
    CHECK(!vk_send(&other, &v, VK_BACK, 3));
    mark('n');
}

static int from_interrupt;
static void send_inside(void *q)
{
    from_interrupt = vk_send(q, &(int){77}, VK_BACK, 0);
}

static void queues(void)
{
    int data[3], v = 0;
    vk_queue_init(&other, data, sizeof(int), 3, 0);
    for (int round = 0; round < 5; ++round) {   /* past the end of the ring */
        for (int i = 1; i <= 2; ++i)
            CHECK(vk_send(&other, &i, VK_BACK, 0));
        CHECK(vk_send(&other, &(int){9}, VK_FRONT, 0));
        CHECK(!vk_send(&other, &(int){8}, VK_BACK, 0));
        CHECK(!vk_send(&other, &(int){8}, VK_FRONT, 0));
        CHECK(vk_receive(&other, &v, 0));
        CHECK_EQ(v, 9);
        CHECK(vk_receive(&other, &v, 0));
        CHECK_EQ(v, 1);
        CHECK(vk_receive(&other, &v, 0));
        CHECK_EQ(v, 2);
        CHECK(!vk_receive(&other, &v, 0));
        CHECK(vk_send(&other, &round, VK_BACK, 0));
        CHECK(vk_receive(&other, &v, 0));
        CHECK_EQ(v, round);
    }

    /* A full queue holds the sender. Its item keeps its place. */
    for (int i = 1; i <= 3; ++i)
        vk_send(&other, &i, VK_BACK, 0);
    vk_task_start(send_two, "s", 2048, NULL, 12);
    TRACE("");
    CHECK(vk_receive(&other, &v, 0));
    CHECK_EQ(v, 1);
    TRACE("s");
    vk_sleep(4);
    TRACE("n");
    CHECK_EQ(vk_waiting(&other), 3);
    static const int want[] = {2, 3, 5};
    for (int i = 0; i < 3; ++i) {
        CHECK(vk_receive(&other, &v, 0));
        CHECK_EQ(v, want[i]);
    }

    /* From an interrupt into the buffer of the task that waits. */
    vendor_host_at(vk_now() + 500, send_inside, &other);
    CHECK(vk_receive(&other, &v, 10));
    CHECK_EQ(v, 77);
    CHECK_EQ(from_interrupt, 1);
    CHECK_EQ(vk_waiting(&other), 0);

    int one;
    vk_queue_init(&other, &one, sizeof one, 1, 0);
    CHECK(vk_send(&other, &(int){1}, VK_OVERWRITE, 0));
    CHECK(vk_send(&other, &(int){2}, VK_OVERWRITE, 0));
    CHECK_EQ(vk_waiting(&other), 1);
    CHECK(vk_receive(&other, &v, 0));
    CHECK_EQ(v, 2);
}

/* ---- Mutexes */

static void hold_first(void *name)
{
    CHECK(vk_lock(&first, VK_FOREVER));
    mark(*(const char *)name);
    vendor_host_spend(1000);
    mark((char)(*(const char *)name - 32));
    CHECK(vk_unlock(&first));
    mark('.');
}

static void inversion(void)
{
    vk_mutex_init(&first);
    vk_task_start(hold_first, "l", 2048, "l", 3);
    vk_sleep(1);                /* l has the mutex and is at work */
    TRACE("l");
    vk_task_start(hold_first, "h", 2048, "h", 12);
    /* m must not get in while h waits for l. */
    vk_task_start(compute, "m", 2048, "m", 8);
    vk_sleep(10);
    TRACE("LhH.mM.");
}

static void lock_within(void *ms)
{
    mark(vk_lock(&first, (uint32_t)(uintptr_t)ms) ? 'y' : 'n');
}

static void hold_both(void *unused)
{
    (void)unused;
    CHECK(vk_lock(&second, VK_FOREVER));
    CHECK(vk_lock(&first, VK_FOREVER));
    mark('m');
    vk_unlock(&first);
    vk_unlock(&second);
}

static void want_second(void *unused)
{
    (void)unused;
    CHECK(vk_lock(&second, VK_FOREVER));
    mark('t');
    vk_unlock(&second);
}

static vk_task_t *low;

static void mutexes(void)
{
    vk_mutex_init(&first);
    vk_mutex_init(&second);
    vk_queue_init(&gate, NULL, 0, 1, 0);
    CHECK(vk_lock(&first, 0));
    CHECK(vk_lock(&first, 0));
    vk_task_start(lock_within, "x", 2048, (void *)0, 12);
    TRACE("n");
    CHECK(vk_unlock(&first));
    vk_task_start(lock_within, "x", 2048, (void *)2, 12);       /* still ours */
    CHECK_EQ(vk_task_self()->priority, 12);
    vk_sleep(3);
    TRACE("n");
    CHECK_EQ(vk_task_self()->priority, 10);     /* it gave up */
    CHECK(vk_unlock(&first));
    CHECK(!first.owner);

    /* The highest waiter owns it before anybody else can ask. */
    low = vk_task_start(hold_while, "l", 2048, NULL, 5);
    vk_sleep(1);
    vk_task_t *a = vk_task_start(hold_while, "a", 2048, NULL, 11);
    vk_task_t *b = vk_task_start(hold_while, "b", 2048, NULL, 12);
    CHECK_EQ(low->priority, 12);
    give(&gate);                /* low runs with 12, unlocks, falls back to 5 */
    vk_sleep(1);
    CHECK(first.owner == b);
    CHECK(!vk_lock(&first, 0));
    vk_task_end(b);             /* what it owned goes to the next */
    CHECK(first.owner == a);
    vk_task_end(a);
    CHECK(!first.owner);

    /* A chain: t waits for m, which waits for l. All get t's priority. */
    vk_mutex_init(&first);
    vk_mutex_init(&second);
    low = vk_task_start(hold_while, "l", 2048, NULL, 3);
    vk_sleep(1);
    vk_task_t *m = vk_task_start(hold_both, "m", 2048, NULL, 4);
    vk_sleep(1);
    CHECK_EQ(low->priority, 4);
    vk_task_t *t = vk_task_start(want_second, "t", 2048, NULL, 13);
    CHECK_EQ(m->priority, 13);
    CHECK_EQ(low->priority, 13);
    vk_task_end(t);
    CHECK_EQ(m->priority, 4);
    CHECK_EQ(low->priority, 4);
    give(&gate);
    vk_sleep(1);
    TRACE("m");

    /* Dropped while others wait and its owner still has it. */
    CHECK(vk_lock(&first, 0));
    vk_task_start(lock_within, "x", 2048, (void *)(uintptr_t)VK_FOREVER, 12);
    CHECK_EQ(vk_task_self()->priority, 12);
    vk_mutex_drop(&first);
    TRACE("n");
    CHECK_EQ(vk_task_self()->priority, 10);
    CHECK(!vk_task_self()->held);
    vk_mutex_init(&first);

    /* Of two mutexes, the one that is left still counts. */
    CHECK(vk_lock(&first, 0));
    CHECK(vk_lock(&second, 0));
    t = vk_task_start(want_second, "t", 2048, NULL, 11);
    vk_task_start(lock_within, "x", 2048, (void *)(uintptr_t)VK_FOREVER, 12);
    CHECK_EQ(vk_task_self()->priority, 12);
    CHECK(vk_unlock(&first));
    CHECK_EQ(vk_task_self()->priority, 11);
    CHECK(vk_unlock(&second));
    CHECK_EQ(vk_task_self()->priority, 10);
    TRACE("yt");
}

/* ---- Event groups */

static uint32_t seen[2];
static void wait_any(void *unused)
{
    (void)unused;
    seen[0] = vk_events_wait(&events, 6, true, false, VK_FOREVER);
    mark('a');
}

static void wait_all(void *unused)
{
    (void)unused;
    seen[1] = vk_events_wait(&events, 6, false, true, VK_FOREVER);
    mark('b');
}

static void event_groups(void)
{
    events.bits = 0;
    vk_task_start(wait_any, "a", 2048, NULL, 12);
    vk_task_start(wait_all, "b", 2048, NULL, 12);
    vk_events_set(&events, 1);
    TRACE("");
    CHECK_EQ(vk_events_set(&events, 2), 1);     /* a took the 2 away */
    TRACE("a");
    CHECK_EQ(seen[0], 3);
    vk_task_start(wait_any, "a", 2048, NULL, 12);
    CHECK_EQ(vk_events_set(&events, 6), 1);     /* both get what one clears */
    TRACE("ba");
    CHECK_EQ(seen[0], 7);
    CHECK_EQ(seen[1], 7);
    CHECK_EQ(vk_events_wait(&events, 1, true, true, 0), 1);
    CHECK_EQ(events.bits, 0);
    uint64_t t = vk_now();
    CHECK_EQ(vk_events_wait(&events, 8, true, true, 3), 0);
    CHECK_EQ(vk_now() - t, 3000);
    vk_events_set(&events, 12);
    CHECK_EQ(vk_events_clear(&events, 4), 12);
    CHECK_EQ(vk_events_wait(&events, 12, false, true, 0), 8);
    CHECK_EQ(events.bits, 8);
}

/* ---- Timers */

static struct {
    uint64_t at[16];
    unsigned n;
} fired[4];
static vk_timer_t timer[4];

static void fire(void *which)
{
    unsigned i = (unsigned)(uintptr_t)which;
    if (fired[i].n < 16)
        fired[i].at[fired[i].n] = vk_now();
    ++fired[i].n;
    mark((char)('0' + i));
    CHECK(vk_may_wait());
    CHECK_EQ(vk_task_self()->priority, VK_TIMERS);
}

static void stops_itself(void *t)
{
    fire((void *)3);
    if (fired[3].n == 3)
        vk_timer_stop(t);
}

static void arm_inside(void *t)
{
    vk_timer_arm(t, 100, false);
}

static void timers(void)
{
    memset(fired, 0, sizeof fired);
    memset(timer, 0x5a, sizeof timer);          /* the driver does not clear them */
    for (unsigned i = 0; i < 4; ++i)
        vk_timer_set(&timer[i], fire, (void *)(uintptr_t)i);
    uint64_t t = vk_now();
    vk_timer_arm(&timer[0], 3000, false);
    vk_timer_arm(&timer[1], 1000, false);
    vk_timer_arm(&timer[2], 2000, false);
    vk_timer_arm(&timer[3], 1000, false);       /* after its equal */
    vk_sleep(10);
    TRACE("1320");
    CHECK_EQ(fired[0].at[0] - t, 3000);
    CHECK_EQ(fired[1].at[0] - t, 1000);
    CHECK_EQ(fired[2].at[0] - t, 2000);

    vk_timer_arm(&timer[0], 1500, true);
    vk_timer_arm(&timer[1], 100, false);
    vk_timer_arm(&timer[1], 4000, false);       /* arming again replaces */
    t = vk_now();
    vk_sleep(5);
    vk_timer_stop(&timer[0]);
    vk_sleep(5);
    TRACE("0010");
    CHECK_EQ(fired[0].at[1] - t, 1500);
    CHECK_EQ(fired[0].at[2] - t, 3000);
    CHECK_EQ(fired[0].at[3] - t, 4500);
    CHECK_EQ(fired[1].at[1] - t, 4000);

    vk_timer_set(&timer[3], stops_itself, &timer[3]);
    vk_timer_arm(&timer[3], 500, true);
    vk_sleep(5);
    TRACE("33");

    vk_timer_arm(&timer[2], 500, false);
    vk_timer_set(&timer[2], fire, (void *)2);   /* setting disarms */
    vk_sleep(1);
    TRACE("");

    vendor_host_at(vk_now() + 200, arm_inside, &timer[2]);
    t = vk_now();
    vk_sleep(1);
    TRACE("2");
    CHECK_EQ(fired[2].at[1] - t, 300);

    /* Longer than one step, and longer than 32 bits of us. */
    memset(fired, 0, sizeof fired);
    static const uint64_t LONG[] = {(1u << 30), (1u << 30) + 1, 3ull << 30, 5000000000ull};
    t = vk_now();
    for (unsigned i = 0; i < 4; ++i) {
        vk_timer_set(&timer[i], fire, (void *)(uintptr_t)i);
        vk_timer_arm(&timer[i], LONG[i], false);
    }
    vk_sleep(5100000);
    TRACE("0123");
    for (unsigned i = 0; i < 4; ++i) {
        CHECK_EQ(fired[i].n, 1);
        CHECK_EQ(fired[i].at[0] - t, LONG[i]);
    }

    /* A repeating one that fell behind does not make up for all of it. */
    vk_timer_arm(&timer[1], 1000, true);
    vk_enter();
    vendor_host_spend(50000);
    vk_leave();
    vk_timer_stop(&timer[1]);
    vk_sleep(5);
    TRACE("1");
    vk_timer_arm(&(vk_timer_t){0}, 5, false);   /* without a function: nothing */
    vk_sleep(1);
}

static void sleeper(void *unused)
{
    (void)unused;
    for (int i = 0; i < 20; ++i) {
        uint64_t t = vk_now();
        vk_sleep(3000);
        CHECK_EQ(vk_now() - t, 3000000);
    }
}

/* 60 s at 80 MHz: the counter wraps after 53.7 s. */
static void clock_wraps(void)
{
    uint64_t t = vk_now();
    sleeper(NULL);
    CHECK_EQ(vk_now() - t, 60000000);
    vk_sleep(100000);
    CHECK_EQ(vk_now() - t, 160000000);
}

/* ---- The heap */

static uint32_t seed = 1;
static uint32_t dice(uint32_t n)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % n;
}

static void heap(void)
{
    enum { N = 60 };
    static uint8_t two[3000];
    struct { uint8_t *p; size_t n; uint8_t v; } b[N] = {0};
    vendor_host_start(0);
    vk_heap_init();
    CHECK(!vk_malloc(1));
    CHECK(!vk_heap_add(two, 40));
    CHECK(vk_heap_add(memory + 1, 20000));      /* not aligned */
    CHECK(vk_heap_add(two, sizeof two));
    vk_heap_facts_t f;
    uint32_t all = vk_heap_free();
    CHECK(all > 22900 && all < 23000);
    for (int i = 0; i < 40000; ++i) {
        unsigned at = dice(N);
        size_t n = dice(16) ? dice(200) : dice(4000);
        for (size_t j = 0; j < b[at].n; ++j)
            if (b[at].p[j] != b[at].v) {
                CHECK(!"a block changed");
                return;
            }
        uint8_t *p = b[at].p;
        if (p && dice(4) == 0) {
            uint8_t *q = vk_realloc(p, n + 1);
            if (q) {
                for (size_t j = 0; j < b[at].n && j <= n; ++j)
                    CHECK(q[j] == b[at].v);
                b[at].p = q;
                b[at].n = n + 1;
            }
        } else if (p) {
            vk_free(p);
            b[at].p = NULL;
            b[at].n = 0;
        } else {
            b[at].p = i & 1 ? vk_malloc(n) : vk_calloc(1, n);
            b[at].n = b[at].p ? n : 0;
            CHECK(!((uintptr_t)b[at].p & 3));
            if (b[at].p && !(i & 1))
                for (size_t j = 0; j < n; ++j)
                    CHECK(!b[at].p[j]);
        }
        if (b[at].p)
            memset(b[at].p, b[at].v = (uint8_t)i, b[at].n);
        if (i % 16 == 0 && !vk_heap_check()) {
            CHECK(!"damaged");
            return;
        }
    }
    vk_heap_facts(&f);
    CHECK(f.refused > 0 && f.most_refused > 0 && f.peak > f.size * 3 / 4);
    CHECK(f.used <= f.peak && f.peak <= f.size);
    for (int i = 0; i < N; ++i)
        vk_free(b[i].p);
    vk_heap_facts(&f);
    CHECK_EQ(f.used, 0);
    CHECK_EQ(f.blocks, 0);
    CHECK_EQ(vk_heap_free(), all);
    CHECK(f.largest > 19900);                   /* the pieces grew together again */

    uint8_t *p = vk_malloc(100);
    vk_free(p);
    vk_free(p);                                 /* twice */
    vk_free(two + 101);                         /* never given */
    vk_free(&f);
    vk_heap_facts(&f);
    CHECK_EQ(f.damaged, 3);
    CHECK(vk_heap_check());
    CHECK(!vk_calloc(SIZE_MAX / 2, 4));
    CHECK(!vk_malloc(SIZE_MAX - 2));
    CHECK(!vk_malloc(20001));
    uint8_t *whole = vk_malloc(19900);
    CHECK(whole);
    CHECK(!vk_malloc(19900));
    vk_free(whole);
    CHECK(vk_heap_check());

    /* The smallest hole that fits, so that the large one stays. */
    uint8_t *q[5];
    static const size_t SIZE[] = {600, 40, 200, 40, 40};
    for (int i = 0; i < 5; ++i)
        q[i] = vk_malloc(SIZE[i]);
    vk_free(q[2]);
    vk_free(q[0]);
    CHECK(vk_malloc(190) == q[2]);
}

int main(void)
{
    run(priorities, 0);
    run(preempted_stays_in_front, 0);
    run(ends, 0);
    run(starts, 0);
    run(look_tells, 0);
    run(stack_guard, 0);
    run(critical, 0);
    run(misuse, 6);
    run(semaphores, 0);
    run(queues, 0);
    run(inversion, 0);
    run(mutexes, 0);
    run(event_groups, 0);
    run(timers, 0);
    run_from(clock_wraps, 0xffffff00u, 0);
    heap();
    TEST_END();
}
