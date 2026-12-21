/* Fiber bookkeeping shared by the Xtensa build and the host tests. Only
 * s3_fiber_prepare, s3_fiber_swap and s3_fiber_leave know the machine. */
#include "fiber.h"

enum { FILL = 0xa5 };

static s3_fiber_context_t scheduler;
static s3_fiber_t *current;

/* Mix in the address so a copied or shifted stack fails the check. */
static uint8_t canary(const s3_fiber_t *f, size_t i)
{
    uintptr_t at = (uintptr_t)f->stack + i;
    return (uint8_t)(0x5a ^ (i * 37) ^ at ^ (at >> 8));
}

bool s3_fiber_intact(const s3_fiber_t *f)
{
    uint8_t diff = 0;
    for (size_t i = 0; i < S3_FIBER_GUARD; ++i)
        diff |= f->stack[i] ^ canary(f, i);
    return !diff;
}

size_t s3_fiber_peak(const s3_fiber_t *f)
{
    size_t i = S3_FIBER_GUARD;
    if (!f->stack)
        return 0;
    while (i < f->size && f->stack[i] == FILL)
        ++i;
    return f->size - i;
}

bool s3_fiber_start(s3_fiber_t *f, void *stack, size_t size, s3_fiber_fn *fn, void *arg)
{
    if (current == f || !fn || !stack || size < S3_FIBER_MIN ||
        (f->state != S3_FIBER_IDLE && f->state != S3_FIBER_DONE && f->state != S3_FIBER_BROKEN))
        return false;
    *f = (s3_fiber_t){.stack = stack, .size = size, .fn = fn, .arg = arg};
    for (size_t i = 0; i < size; ++i)
        f->stack[i] = i < S3_FIBER_GUARD ? canary(f, i) : FILL;
    s3_fiber_prepare(f);
    f->state = S3_FIBER_READY;
    return true;
}

static bool late(const s3_fiber_t *f, uint32_t now)
{
    return f->timed && now - f->deadline <= INT32_MAX;
}

uint32_t s3_fiber_due(const s3_fiber_t *f, uint32_t now)
{
    if (f->state == S3_FIBER_READY)
        return 0;
    if (f->state != S3_FIBER_PARKED)
        return UINT32_MAX;
    if (f->cancelled || late(f, now) || (f->ready && f->ready(f->ready_arg)))
        return 0;
    return f->timed ? f->deadline - now : UINT32_MAX;
}

s3_fiber_state_t s3_fiber_step(s3_fiber_t *f, uint32_t now)
{
    if (current)
        return f->state;
    if (f->state == S3_FIBER_PARKED) {
        bool ok = !f->cancelled && f->ready && f->ready(f->ready_arg);
        if (!ok && !f->cancelled && !late(f, now))
            return S3_FIBER_PARKED;
        f->woken = ok;
    } else if (f->state != S3_FIBER_READY) {
        return f->state;
    }
    if (!s3_fiber_intact(f)) {
        f->state = S3_FIBER_BROKEN;
        return S3_FIBER_BROKEN;
    }
    f->now = now;
    f->state = S3_FIBER_READY;
    current = f;
    s3_fiber_swap(&scheduler, &f->context);
    current = NULL;
    /* Checked on the way back too, before anything else uses the memory. */
    if (!s3_fiber_intact(f) || !s3_fiber_inside(f)) {
        f->state = S3_FIBER_BROKEN;
        return S3_FIBER_BROKEN;
    }
    if (f->state == S3_FIBER_DONE)
        s3_fiber_collect(f);
    return f->state;
}

void s3_fiber_cancel(s3_fiber_t *f)
{
    f->cancelled = true;
}

bool s3_fiber_park(s3_fiber_ready_fn *ready, void *arg, uint32_t timeout)
{
    s3_fiber_t *f = current;
    if (!f || f->cancelled)
        return false;
    if (timeout > INT32_MAX && timeout != S3_FIBER_FOREVER)
        timeout = INT32_MAX;
    f->ready = ready;
    f->ready_arg = arg;
    f->timed = timeout != S3_FIBER_FOREVER;
    f->deadline = f->now + timeout;
    f->woken = false;
    f->state = S3_FIBER_PARKED;
    s3_fiber_swap(&f->context, &scheduler);
    f->ready = NULL;
    return f->woken;
}

bool s3_fiber_sleep(uint32_t ms)
{
    s3_fiber_park(NULL, NULL, ms);
    return current && !current->cancelled;
}

bool s3_fiber_yield(void)
{
    return s3_fiber_sleep(0);
}

void s3_fiber_exit(int result)
{
    s3_fiber_t *f = current;
    f->result = result;
    f->state = S3_FIBER_DONE;
    s3_fiber_leave(&f->context, &scheduler);
}

void s3_fiber_main(s3_fiber_t *f)
{
    s3_fiber_exit(f->fn(f->arg));
}

s3_fiber_t *s3_fiber_self(void)
{
    return current;
}

uint32_t s3_fiber_now(void)
{
    return current ? current->now : 0;
}

bool s3_fiber_cancelled(void)
{
    return current && current->cancelled;
}

#ifdef __XTENSA__
/* The first resume returns through s3_fiber_landing as if from a call4.
 * The ROM's underflow handler then loads the landing frame's a0 to a3
 * from the 16 bytes below the stack pointer saved here. The landing
 * frame's own stack pointer sits 16 bytes below the top, so a later
 * overflow of the fiber's first C frame stays inside the stack. */
void s3_fiber_landing(void);

void s3_fiber_prepare(s3_fiber_t *f)
{
    uint32_t top = ((uint32_t)(uintptr_t)f->stack + f->size) & ~15u;
    uint32_t landing_sp = top - 16, sp = landing_sp - 32;
    uint32_t *base = (uint32_t *)(uintptr_t)(sp - 16);
    base[0] = 0;
    base[1] = landing_sp;
    base[2] = (uint32_t)(uintptr_t)f;
    base[3] = 0;
    /* Bits 31:30 of a0 give the caller's window increment, 1 for call4.
     * Code runs from 0x40000000 to 0x7fffffff, so they already read 01. */
    f->context.a0 = (uint32_t)(uintptr_t)s3_fiber_landing;
    f->context.a1 = sp;
}

bool s3_fiber_inside(const s3_fiber_t *f)
{
    if (f->state == S3_FIBER_DONE)
        return true;
    uint32_t low = (uint32_t)(uintptr_t)f->stack + S3_FIBER_GUARD;
    return f->context.a1 >= low && f->context.a1 <= (uint32_t)(uintptr_t)f->stack + f->size;
}

void s3_fiber_collect(s3_fiber_t *f)
{
    (void)f;
}
#endif
