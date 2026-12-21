/* Cooperative fibers on caller-provided stacks. One runs at a time and
 * switches only when it parks. The scheduler resumes a parked fiber when
 * its condition holds or its deadline passes. Never switch from an
 * interrupt. Times are scheduler milliseconds modulo 2^32. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    S3_FIBER_GUARD = 32,     /* canary bytes at the bottom of each stack */
    S3_FIBER_MIN = 512,      /* smallest accepted stack */
    S3_FIBER_FOREVER = UINT32_MAX,
};

typedef enum {
    S3_FIBER_IDLE,           /* never started or already collected */
    S3_FIBER_READY,          /* runs on the next step */
    S3_FIBER_PARKED,
    S3_FIBER_DONE,           /* fn returned, result is valid */
    S3_FIBER_BROKEN,         /* canary or stack pointer check failed, never resumed */
} s3_fiber_state_t;

typedef int s3_fiber_fn(void *arg);
typedef bool s3_fiber_ready_fn(void *arg);

/* The saved return address and stack pointer on Xtensa. On the host,
 * a thread that waits for its turn. */
typedef struct {
#ifdef __XTENSA__
    uint32_t a0, a1;
#else
    void *host;
#endif
} s3_fiber_context_t;

typedef struct s3_fiber {
    s3_fiber_context_t context;
    uint8_t *stack;
    size_t size;
    s3_fiber_fn *fn;
    void *arg;
    s3_fiber_ready_fn *ready;
    void *ready_arg;
    uint32_t deadline, now;
    int result;
    uint8_t state;
    bool timed, woken, cancelled;
} s3_fiber_t;

/* Fill the stack with the pattern and the canary and make it ready. */
bool s3_fiber_start(s3_fiber_t *f, void *stack, size_t size, s3_fiber_fn *fn, void *arg);
/* Called by the scheduler. Runs the fiber until it parks or ends if it
 * is runnable at now. Returns the state afterwards. */
s3_fiber_state_t s3_fiber_step(s3_fiber_t *f, uint32_t now);
/* Zero means runnable now. UINT32_MAX means it waits for a condition only. */
uint32_t s3_fiber_due(const s3_fiber_t *f, uint32_t now);
/* Ask a fiber to stop. Its parks return false from now on. */
void s3_fiber_cancel(s3_fiber_t *f);
/* Bytes of stack ever touched, including the switch's own frames. */
size_t s3_fiber_peak(const s3_fiber_t *f);
bool s3_fiber_intact(const s3_fiber_t *f);

/* Only on a fiber. Park until ready(arg) holds or timeout ms pass. A NULL
 * ready waits for the timeout only. True when ready, false on timeout or
 * after s3_fiber_cancel. */
bool s3_fiber_park(s3_fiber_ready_fn *ready, void *arg, uint32_t timeout);
bool s3_fiber_sleep(uint32_t ms);
bool s3_fiber_yield(void);
/* End the calling fiber at once with this result. */
__attribute__((noreturn)) void s3_fiber_exit(int result);
s3_fiber_t *s3_fiber_self(void);
/* The time of the step that resumed the calling fiber. */
uint32_t s3_fiber_now(void);
bool s3_fiber_cancelled(void);

/* Architecture layer: fiber_s3.S on Xtensa, tests/fiber_host.c on the host. */
void s3_fiber_prepare(s3_fiber_t *f);
void s3_fiber_swap(s3_fiber_context_t *save, s3_fiber_context_t *load);
__attribute__((noreturn)) void s3_fiber_leave(s3_fiber_context_t *save, s3_fiber_context_t *load);
void s3_fiber_collect(s3_fiber_t *f);
bool s3_fiber_inside(const s3_fiber_t *f);
/* The entry for a new fiber, called on its own stack. */
__attribute__((noreturn)) void s3_fiber_main(s3_fiber_t *f);
