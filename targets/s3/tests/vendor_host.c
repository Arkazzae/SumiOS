#include "vendor_host.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct token {
    pthread_t thread;
    vk_task_t *task;
    unsigned long run;
    bool started;
    struct token *next;
} token_t;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t moved = PTHREAD_COND_INITIALIZER;
static token_t *turn;           /* whose turn it is; NULL is the test's own thread */
static unsigned long run_now;
static bool ended;
static token_t *tokens;         /* every task's, until vendor_host_off() */
static unsigned alive;          /* threads */

/* Beside the test: this CPU runs until then, in cycles, and stands. */
static bool beside;
static token_t *stands;
static uint64_t until;

static uint32_t cycles, alarm_at;
static uint64_t passed;         /* cycles since the start */
static bool masked, inside, pending, alarmed;
unsigned vendor_host_broken;

enum { EVENTS = 64 };
static struct {
    uint64_t at;
    void (*fn)(void *);
    void *arg;
} event[EVENTS];

static __thread token_t *me;

static void wait_turn(token_t *t)
{
    while (turn != t || (t && t->run != run_now)) {
        if (t && (t->run != run_now || ended)) {
            --alive;
            pthread_cond_broadcast(&moved);
            pthread_mutex_unlock(&lock);
            pthread_exit(NULL);
        }
        pthread_cond_wait(&moved, &lock);
    }
}

static void *body(void *arg)
{
    me = arg;
    pthread_mutex_lock(&lock);
    wait_turn(me);
    pthread_mutex_unlock(&lock);
    masked = false;
    vk_task_main();
}

static void give_turn(token_t *t)
{
    if (t && !t->started) {
        t->started = true;
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
        ++alive;
        if (pthread_create(&t->thread, &a, body, t))
            abort();
    }
    turn = t;
    pthread_cond_broadcast(&moved);
}

/* The other CPU's time has come. This one goes on where it is, later. */
static void stand(void)
{
    if (!beside || passed < until)
        return;
    pthread_mutex_lock(&lock);
    stands = me;
    turn = NULL;
    pthread_cond_broadcast(&moved);
    wait_turn(me);
    pthread_mutex_unlock(&lock);
}

/* What the chip does once nothing is masked. */
static void interrupts(void)
{
    for (;;) {
        bool any = false;
        inside = masked = true;
        for (unsigned i = 0; i < EVENTS; ++i)
            if (event[i].fn && event[i].at <= passed) {
                void (*fn)(void *) = event[i].fn;
                event[i].fn = NULL;
                fn(event[i].arg);
                any = true;
            }
        if (alarmed && (int32_t)(cycles - alarm_at) >= 0) {
            alarmed = false;
            vk_alarm();
            any = true;
        }
        inside = masked = false;
        if (pending) {
            pending = false;
            any = true;
            masked = true;
            token_t *next = vk_switch(me);
            masked = false;
            if (next != me) {
                pthread_mutex_lock(&lock);
                give_turn(next);
                wait_turn(me);
                pthread_mutex_unlock(&lock);
            }
        }
        if (!any)
            return;
    }
}

uint32_t vk_port_mask(void)
{
    uint32_t old = masked;
    masked = true;
    return old;
}

void vk_port_unmask(uint32_t old)
{
    masked = old;
    if (!old && !inside && me)
        interrupts();
}

bool vk_port_inside(void) { return inside; }
void vk_port_pend(void) { pending = true; }
bool vendor_host_masked(void) { return masked; }

void vk_port_alarm(uint32_t in)
{
    alarm_at = cycles + in;
    alarmed = true;
}

void vk_port_prepare(vk_task_t *task)
{
    token_t *t = calloc(1, sizeof *t);
    if (!t)
        abort();
    t->task = task;
    t->run = run_now;
    t->next = tokens;
    tokens = t;
    task->sp = t;
}

void vk_port_broken(const vk_task_t *task)
{
    ++vendor_host_broken;
    memset(task->stack, 0xa5, VK_GUARD);
}

static void step(uint32_t n)
{
    cycles += n;
    passed += n;
}

/* Beside another CPU, looking at the clock takes time: whoever waits for it
 * without a call of the kernel gets there. */
uint32_t vk_port_cycles(void)
{
    if (beside && me)
        step(8);
    return cycles;
}

/* Nobody wants the CPU, so the time goes on to what comes next. */
void vk_port_idle(void)
{
    uint64_t next = alarmed ? passed + (uint32_t)(alarm_at - cycles) : UINT64_MAX;
    for (unsigned i = 0; i < EVENTS; ++i)
        if (event[i].fn && event[i].at < next)
            next = event[i].at;
    if (beside && next > until)
        next = until;
    if (next == UINT64_MAX)
        abort();
    if (next > passed)
        step((uint32_t)(next - passed));
    stand();
    interrupts();
}

void vk_port_begin(void *sp)
{
    if (beside) {
        stands = sp;
        return;
    }
    pthread_mutex_lock(&lock);
    give_turn(sp);
    while (!ended)
        pthread_cond_wait(&moved, &lock);
    turn = NULL;
    ++run_now;                  /* sends the threads of this run home */
    pthread_cond_broadcast(&moved);
    pthread_mutex_unlock(&lock);
}

void vendor_host_start(uint32_t at)
{
    pthread_mutex_lock(&lock);
    ++run_now;
    pthread_cond_broadcast(&moved);
    pthread_mutex_unlock(&lock);
    cycles = at;
    passed = 0;
    ended = masked = inside = pending = alarmed = false;
    memset(event, 0, sizeof event);
    vendor_host_broken = 0;
}

void vendor_host_run(void)
{
    vk_run();
}

void vendor_host_beside(void) { beside = true; }

void vendor_host_pass(uint32_t us)
{
    until = passed + (uint64_t)us * VENDOR_MHZ;
    if (!stands) {
        step(us * VENDOR_MHZ);
        return;
    }
    pthread_mutex_lock(&lock);
    token_t *t = stands;
    stands = NULL;
    give_turn(t);
    while (turn)
        pthread_cond_wait(&moved, &lock);
    pthread_mutex_unlock(&lock);
}

void vendor_host_off(void)
{
    pthread_mutex_lock(&lock);
    stands = NULL;
    ++run_now;
    pthread_cond_broadcast(&moved);
    while (alive)
        pthread_cond_wait(&moved, &lock);
    pthread_mutex_unlock(&lock);
    for (token_t *t = tokens, *next; t; t = next) {
        next = t->next;
        free(t);
    }
    tokens = NULL;
    memset(event, 0, sizeof event);
    pending = alarmed = masked = false;
}

void vendor_host_end(void)
{
    pthread_mutex_lock(&lock);
    ended = true;
    pthread_cond_broadcast(&moved);
    pthread_mutex_unlock(&lock);
    pthread_exit(NULL);
}

void vendor_host_spend(uint32_t us)
{
    for (uint32_t i = 0; i < us; ++i) {
        step(VENDOR_MHZ);
        stand();
        if (!masked)
            interrupts();
    }
}

void vendor_host_at(uint64_t us, void (*fn)(void *), void *arg)
{
    for (unsigned i = 0; i < EVENTS; ++i)
        if (!event[i].fn) {
            event[i].at = us * VENDOR_MHZ;
            event[i].arg = arg;
            event[i].fn = fn;
            return;
        }
    abort();
}

void vendor_host_raise(void (*fn)(void *), void *arg)
{
    vendor_host_at(0, fn, arg);
    if (!masked && !inside)
        interrupts();
}
