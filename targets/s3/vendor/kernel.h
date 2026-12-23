/* A small preemptive kernel for the tasks of a closed radio driver. It runs
 * on one CPU that nothing else uses, so the rest of the system keeps its
 * cooperative scheduler and is never interrupted.
 *
 * The highest priority that can run does run. Among equals, the one that has
 * waited longest. A task that is interrupted by a higher one stays in front
 * of its equals; there are no time slices.
 *
 * What a task waits for is handed to it: the giver of a semaphore, the sender
 * of an item and the owner of a mutex pass it to the waiter themselves. So
 * nobody can take it in between, and a waiter runs once.
 *
 * There are few tasks, so every search walks all of them. That keeps out the
 * lists that go wrong.
 *
 * vk_enter and vk_leave mask the interrupts and may nest. Every call here may
 * come from a task. Those marked "any" may come from an interrupt too. A call
 * that would have to wait inside an interrupt or a critical section fails and
 * is counted in vk_facts_t.misused. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    VK_FOREVER = UINT32_MAX,    /* a time to wait, in ms */
    VK_PRIORITIES = 25,         /* 0 to 24 */
    VK_TIMERS = 22,             /* the priority of the timers' task */
    VK_STACK_LEAST = 768,       /* bytes */
    VK_IDLE_STACK = 768,
    VK_TIMER_STACK = 3072,      /* the drivers' callbacks run on it */
    VK_GUARD = 32,              /* pattern under each stack, bytes */
};

typedef struct vk_task vk_task_t;
typedef struct vk_mutex vk_mutex_t;

typedef struct {
    uint32_t item, room;        /* bytes in an item, items that fit */
    uint32_t count, head;
    uint8_t *data;              /* room * item bytes, NULL without */
} vk_queue_t;

struct vk_mutex {
    vk_task_t *owner;
    vk_mutex_t *next;           /* the owner's others */
    uint32_t depth;
};

typedef struct {
    uint32_t bits;
} vk_events_t;

/* The layout is that of the ROM's ETSTimer, which the drivers allocate. */
typedef struct vk_timer {
    struct vk_timer *next;
    uint32_t expire;
    uint32_t period;            /* us, or what is left of a long wait */
    void (*fn)(void *arg);
    void *arg;
} vk_timer_t;

typedef struct {
    uint64_t us;                /* since vk_init */
    uint32_t switches, idle;    /* idle counts up whenever nobody wants to run */
    uint32_t misused;
    uint32_t tasks, least_free; /* bytes that the fullest stack never touched */
    const char *broken;         /* the name of a task that left its stack */
} vk_facts_t;

/* Memory for tasks, given back when they end. */
void vk_init(uint32_t cycles_per_us, void *(*take)(size_t), void (*give)(void *));
/* Runs the tasks created so far. Never returns. */
void vk_run(void);
void vk_facts(vk_facts_t *out);

typedef struct {
    const char *name;
    const char *does;           /* "runs", "ready", or what it waits for */
    const void *object;         /* the queue, mutex or events that it waits for */
    const char *owner;          /* of that mutex */
    const uint32_t *sp;         /* its frame, unless it runs */
    uint32_t free;              /* bytes that its stack never touched */
    uint8_t priority;           /* without what it inherits */
    bool timed;                 /* it waits for a time at most */
} vk_look_t;
/* Task number i, false behind the last one. */
bool vk_look(unsigned i, vk_look_t *out);

void vk_enter(void);                                                      /* any */
void vk_leave(void);                                                      /* any */
bool vk_may_wait(void);         /* neither inside an interrupt nor masked */ /* any */
uint64_t vk_now(void);                                                    /* any, us */

/* `size` bytes of stack. NULL without memory. The name is not copied.
 * Priority 0 is the idle task's, a request for it gets 1. */
vk_task_t *vk_task_start(void (*fn)(void *), const char *name, uint32_t size, void *arg,
                         unsigned priority);
/* The same, with *handle written before the task can run. */
bool vk_task_start_as(vk_task_t **handle, void (*fn)(void *), const char *name, uint32_t size,
                      void *arg, unsigned priority);
/* NULL for the task that calls. A task that returns ends itself. The mutexes
 * it still owns go to those who wait for them. */
void vk_task_end(vk_task_t *task);
vk_task_t *vk_task_self(void);                                            /* any */
vk_queue_t *vk_task_signal(void);       /* the calling task's own semaphore, 0 of 1 */
void vk_sleep(uint32_t ms);
void vk_yield(void);

/* A semaphore is a queue without items: its room is the largest count. */
void vk_queue_init(vk_queue_t *q, void *data, uint32_t item, uint32_t room, uint32_t count);
enum { VK_BACK, VK_FRONT, VK_OVERWRITE };
bool vk_send(vk_queue_t *q, const void *item, int where, uint32_t ms);    /* any with 0 ms */
bool vk_receive(vk_queue_t *q, void *item, uint32_t ms);                  /* any with 0 ms */
uint32_t vk_waiting(const vk_queue_t *q);                                 /* any */
/* Before the memory goes: whoever still waits gives up. */
void vk_drop(const void *object);

/* The owner may lock again. While a higher task waits, the owner has its
 * priority. */
void vk_mutex_init(vk_mutex_t *m);
void vk_mutex_drop(vk_mutex_t *m);      /* as vk_drop, and the owner forgets it */
bool vk_lock(vk_mutex_t *m, uint32_t ms);
bool vk_unlock(vk_mutex_t *m);

uint32_t vk_events_set(vk_events_t *e, uint32_t bits);                    /* any */
uint32_t vk_events_clear(vk_events_t *e, uint32_t bits);                  /* any */
/* The bits as they were when the wait ended, before any was cleared. */
uint32_t vk_events_wait(vk_events_t *e, uint32_t bits, bool clear, bool all, uint32_t ms);

/* fn runs in the timers' task. Setting it disarms the timer. One that repeats
 * does so at least every 2^30 us, 18 minutes. */
void vk_timer_set(vk_timer_t *t, void (*fn)(void *), void *arg);
void vk_timer_arm(vk_timer_t *t, uint64_t us, bool repeat);               /* any */
void vk_timer_stop(vk_timer_t *t);                                        /* any */

/* For the port only, with the interrupts masked. */
void vk_alarm(void);            /* the time of vk_port_alarm has come */
void *vk_switch(void *sp);      /* keep the running task's frame, return the next one's */
__attribute__((noreturn)) void vk_task_main(void); /* where a new task starts */
struct vk_task {
    void *sp;                   /* first: port_s3.S and vk_switch */
    vk_task_t *next;
    uint8_t *stack;
    uint32_t size;
    void (*fn)(void *);
    void *arg;
    const char *name;
    uint8_t priority, base;     /* with and without what it inherits */
    uint8_t state, why;
    bool timed, ok, all, clear, front;
    uint32_t turn;              /* its place among equals, lower first */
    uint64_t wake;
    const void *object;         /* what it waits for */
    void *item;
    uint32_t bits;
    vk_mutex_t *held;
    vk_queue_t signal;
};

/* What the CPU provides: port_s3.c, on the host tests/vendor_host.c. */
uint32_t vk_port_mask(void);
void vk_port_unmask(uint32_t old);
bool vk_port_inside(void);              /* in an interrupt */
void vk_port_pend(void);                /* call vk_switch as soon as nothing is masked */
void vk_port_alarm(uint32_t cycles);    /* call vk_alarm after that many */
uint32_t vk_port_cycles(void);
void vk_port_prepare(vk_task_t *task);  /* a frame that starts vk_task_main */
void vk_port_idle(void);                /* until the next interrupt */
void vk_port_begin(void *sp);           /* continue there, never returns */
void vk_port_broken(const vk_task_t *task); /* it left its stack: stop everything */
