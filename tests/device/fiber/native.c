/* Fibers on the emulated ESP32-S3: many switches across deep windowed
 * call chains, a spill check of WINDOWSTART, the switch cost and a
 * deliberate stack overflow caught by the canary. Emulator only. */
#include "boot/uart.h"
#include "boot/loader/trial.h"
#include "fiber.h"

enum { FIBERS = 3, STACK = 4096, ROUNDS = 2000 };

int s3_fiber_spill_probe(void);

static uint8_t stacks[FIBERS][STACK] __attribute__((aligned(16)));
static s3_fiber_t fibers[FIBERS];
static unsigned spill_failures, switches;

/* The small stack sits on top of a sacrificial pad, so the overflow
 * below stays inside this object. */
static struct {
    uint8_t pad[3072];
    uint8_t stack[1024];
} overflow __attribute__((aligned(16)));

static uint32_t cycles(void)
{
    uint32_t c;
    __asm__ volatile("rsr.ccount %0" : "=a"(c));
    return c;
}

static void number(const char *label, uint32_t v)
{
    char text[16];
    unsigned n = sizeof text;
    text[--n] = 0;
    text[--n] = '\n';
    do
        text[--n] = (char)('0' + v % 10);
    while ((v /= 10) && n);
    emit(label);
    emit(text + n);
}

/* Keeps eight values in registers across the call below it, so a bad
 * spill or fill changes the result. */
static uint32_t __attribute__((noinline)) dive(unsigned depth, uint32_t seed, bool park)
{
    uint32_t a = seed * 3 + 1, b = seed ^ 0x9e3779b9, c = seed + depth, d = a ^ c;
    uint32_t e = b + d, f = e * 5, g = f ^ a, h = g + depth * 7;
    uint32_t below = 0;
    if (depth) {
        below = dive(depth - 1, h ^ seed, park);
    } else {
        if (!s3_fiber_spill_probe())
            ++spill_failures;
        if (park)
            s3_fiber_yield();
    }
    return below + a + b + c + d + e + f + g + h;
}

static int worker(void *arg)
{
    unsigned id = (unsigned)(uintptr_t)arg;
    uint32_t sum = 0;
    for (unsigned round = 0; round < ROUNDS; ++round) {
        unsigned depth = (round * 7 + id * 5) % 48;
        uint32_t want = dive(depth, round + id, false);
        if (dive(depth, round + id, true) != want)
            return -1;
        sum += want;
    }
    return (int)(sum & 0x7fffffff);
}

/* The scheduler side also steps from different depths. */
static void step_all(unsigned depth, uint32_t now)
{
    volatile uint32_t keep[4] = {depth, now, depth * 3, now ^ depth};
    if (depth) {
        step_all(depth - 1, now);
    } else {
        for (unsigned i = 0; i < FIBERS; ++i)
            if (s3_fiber_step(&fibers[i], now) == S3_FIBER_PARKED)
                ++switches;
    }
    if (keep[0] != depth || keep[3] != (now ^ depth))
        ++spill_failures;
}

static int pinger(void *arg)
{
    unsigned *count = arg;
    while (s3_fiber_yield())
        ++*count;
    return 0;
}

static uint32_t __attribute__((noinline)) sink(unsigned depth)
{
    volatile uint8_t frame[48];
    for (unsigned i = 0; i < sizeof frame; ++i)
        frame[i] = (uint8_t)(depth + i);
    uint32_t below = depth ? sink(depth - 1) : (s3_fiber_yield(), 0);
    return below + frame[depth % sizeof frame];
}

static int runaway(void *arg)
{
    (void)arg;
    return (int)sink(30);
}

void probe(void)
{
    emit("@fiber-start\n");
    for (unsigned i = 0; i < FIBERS; ++i)
        if (!s3_fiber_start(&fibers[i], stacks[i], STACK, worker, (void *)(uintptr_t)i)) {
            emit("!fiber-start\n");
            return;
        }
    uint32_t now = 0;
    bool done = false;
    while (!done) {
        step_all(now % 23, now);
        ++now;
        done = true;
        for (unsigned i = 0; i < FIBERS; ++i)
            done &= fibers[i].state == S3_FIBER_DONE || fibers[i].state == S3_FIBER_BROKEN;
    }
    for (unsigned i = 0; i < FIBERS; ++i)
        if (fibers[i].state != S3_FIBER_DONE || fibers[i].result < 0) {
            emit("!fiber-result\n");
            return;
        }
    if (spill_failures || !s3_fiber_spill_probe()) {
        emit("!fiber-spill\n");
        return;
    }
    number("fiber: switches ", switches * 2);
    for (unsigned i = 0; i < FIBERS; ++i)
        number("fiber: peak bytes ", (uint32_t)s3_fiber_peak(&fibers[i]));
    emit("@fiber-deep\n");

    /* Each round trip is two switches: into the fiber and back. */
    unsigned count = 0;
    s3_fiber_t *f = &fibers[0];
    s3_fiber_start(f, stacks[0], STACK, pinger, &count);
    s3_fiber_step(f, 0);
    uint32_t start = cycles();
    for (unsigned i = 0; i < 1000; ++i)
        s3_fiber_step(f, i);
    uint32_t spent = cycles() - start;
    s3_fiber_cancel(f);
    s3_fiber_step(f, 0);
    if (count != 1000 || f->state != S3_FIBER_DONE) {
        emit("!fiber-cost\n");
        return;
    }
    number("fiber: cycles per switch ", spent / 2000);
    emit("@fiber-cost\n");

    s3_fiber_t small = {0};
    s3_fiber_start(&small, overflow.stack, sizeof overflow.stack, runaway, NULL);
    s3_fiber_state_t state = s3_fiber_step(&small, 0);
    s3_fiber_state_t again = s3_fiber_step(&small, 1);
    if (state != S3_FIBER_BROKEN || again != S3_FIBER_BROKEN || s3_fiber_intact(&small)) {
        emit("!fiber-canary\n");
        return;
    }
    /* The others still run after one fiber broke. */
    count = 0;
    s3_fiber_start(f, stacks[0], STACK, pinger, &count);
    for (unsigned i = 0; i < 10; ++i)
        s3_fiber_step(f, i);
    if (count != 9) {
        emit("!fiber-after\n");
        return;
    }
    emit("@fiber-canary\n");
    s3_confirm_boot();
    emit("@fiber-done\n");
}
