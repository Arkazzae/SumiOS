#include <string.h>
#include "test.h"
#include "../fiber.h"

static uint8_t stacks[3][2048];
static s3_fiber_t fibers[3];
static unsigned trace[64], traced;
static bool flag;

static void note(unsigned v)
{
    if (traced < 64)
        trace[traced++] = v;
}

static int counter(void *arg)
{
    unsigned id = (unsigned)(uintptr_t)arg, sum = 0;
    for (unsigned i = 0; i < 1000; ++i) {
        sum += i * id;
        if (i < 4)
            note(id * 10 + i);
        if (!s3_fiber_yield())
            return -1;
    }
    return (int)sum;
}

static void interleave(void)
{
    traced = 0;
    CHECK(s3_fiber_start(&fibers[0], stacks[0], sizeof stacks[0], counter, (void *)1));
    CHECK(s3_fiber_start(&fibers[1], stacks[1], sizeof stacks[1], counter, (void *)2));
    CHECK(!s3_fiber_start(&fibers[1], stacks[1], sizeof stacks[1], counter, (void *)2));
    unsigned turns = 0;
    while (fibers[0].state != S3_FIBER_DONE || fibers[1].state != S3_FIBER_DONE) {
        s3_fiber_step(&fibers[0], turns);
        s3_fiber_step(&fibers[1], turns);
        ++turns;
    }
    CHECK_EQ(turns, 1001);
    CHECK_EQ(fibers[0].result, 499500);
    CHECK_EQ(fibers[1].result, 999000);
    static const unsigned want[] = {10, 20, 11, 21, 12, 22, 13, 23};
    CHECK_EQ(traced, 8);
    CHECK(!memcmp(trace, want, sizeof want));
    CHECK(s3_fiber_intact(&fibers[0]) && s3_fiber_intact(&fibers[1]));
}

static bool raised(void *arg)
{
    return *(bool *)arg;
}

static int waiter(void *arg)
{
    (void)arg;
    note(1);
    bool got = s3_fiber_park(raised, &flag, 50);
    note(got ? 2 : 3);
    got = s3_fiber_park(raised, &flag, 50);
    note(got ? 2 : 3);
    note(s3_fiber_now());
    /* A fiber cannot step another fiber or itself. */
    CHECK_EQ(s3_fiber_step(&fibers[1], 0), fibers[1].state);
    CHECK(s3_fiber_self() == &fibers[0]);
    s3_fiber_exit(7);
}

static void conditions(void)
{
    traced = 0;
    flag = false;
    CHECK(s3_fiber_start(&fibers[0], stacks[0], sizeof stacks[0], waiter, NULL));
    CHECK_EQ(s3_fiber_due(&fibers[0], 100), 0);
    CHECK_EQ(s3_fiber_step(&fibers[0], 100), S3_FIBER_PARKED);
    CHECK_EQ(s3_fiber_due(&fibers[0], 120), 30);
    CHECK_EQ(s3_fiber_step(&fibers[0], 149), S3_FIBER_PARKED);
    flag = true;
    CHECK_EQ(s3_fiber_due(&fibers[0], 149), 0);
    CHECK_EQ(s3_fiber_step(&fibers[0], 149), S3_FIBER_PARKED);
    flag = false;
    CHECK_EQ(s3_fiber_step(&fibers[0], 198), S3_FIBER_PARKED);
    CHECK_EQ(s3_fiber_step(&fibers[0], 199), S3_FIBER_DONE);
    CHECK_EQ(fibers[0].result, 7);
    static const unsigned want[] = {1, 2, 3, 199};
    CHECK_EQ(traced, 4);
    CHECK(!memcmp(trace, want, sizeof want));
    CHECK_EQ(s3_fiber_step(&fibers[0], 300), S3_FIBER_DONE);
    CHECK_EQ(s3_fiber_due(&fibers[0], 300), UINT32_MAX);
}

static int forever(void *arg)
{
    (void)arg;
    if (s3_fiber_park(raised, &flag, S3_FIBER_FOREVER))
        return 1;
    /* Once cancelled, every later park fails at once. */
    if (s3_fiber_sleep(10) || s3_fiber_park(NULL, NULL, 0) || !s3_fiber_cancelled())
        return 2;
    return 3;
}

static void cancel(void)
{
    flag = false;
    CHECK(s3_fiber_start(&fibers[2], stacks[2], sizeof stacks[2], forever, NULL));
    CHECK_EQ(s3_fiber_step(&fibers[2], 0), S3_FIBER_PARKED);
    CHECK_EQ(s3_fiber_due(&fibers[2], 0), UINT32_MAX);
    CHECK_EQ(s3_fiber_step(&fibers[2], 1u << 31), S3_FIBER_PARKED);
    s3_fiber_cancel(&fibers[2]);
    CHECK_EQ(s3_fiber_due(&fibers[2], 0), 0);
    CHECK_EQ(s3_fiber_step(&fibers[2], 5), S3_FIBER_DONE);
    CHECK_EQ(fibers[2].result, 3);
    /* Outside a fiber, parking refuses. */
    CHECK(!s3_fiber_park(NULL, NULL, 0));
    CHECK(!s3_fiber_self());
}

static int parked(void *arg)
{
    (void)arg;
    s3_fiber_sleep(1);
    return 1;
}

static void guard(void)
{
    static uint8_t small[S3_FIBER_MIN];
    s3_fiber_t f = {0};
    CHECK(!s3_fiber_start(&f, small, sizeof small - 1, parked, NULL));
    CHECK(!s3_fiber_start(&f, small, sizeof small, NULL, NULL));
    CHECK(s3_fiber_start(&f, small, sizeof small, parked, NULL));
    CHECK_EQ(s3_fiber_peak(&f), 0);
    small[sizeof small - 100] = 0;
    CHECK_EQ(s3_fiber_peak(&f), 100);
    CHECK_EQ(s3_fiber_step(&f, 0), S3_FIBER_PARKED);
    /* One flipped bit anywhere in the canary stops the fiber for good. */
    small[S3_FIBER_GUARD - 1] ^= 0x10;
    CHECK(!s3_fiber_intact(&f));
    CHECK_EQ(s3_fiber_step(&f, 10), S3_FIBER_BROKEN);
    CHECK_EQ(s3_fiber_step(&f, 20), S3_FIBER_BROKEN);
    CHECK_EQ(s3_fiber_due(&f, 20), UINT32_MAX);
    /* The thread of the broken fiber stays parked until the program ends. */
    for (unsigned i = 0; i < S3_FIBER_GUARD; ++i) {
        s3_fiber_t g = {0};
        CHECK(s3_fiber_start(&g, stacks[0], sizeof stacks[0], parked, NULL));
        stacks[0][i] ^= 1;
        CHECK_EQ(s3_fiber_step(&g, 0), S3_FIBER_BROKEN);
        if (g.state != S3_FIBER_BROKEN) {
            /* A missed check let it run. Finish it rather than hang. */
            s3_fiber_cancel(&g);
            s3_fiber_step(&g, 1);
            break;
        }
        s3_fiber_collect(&g);
    }
}

int main(void)
{
    interleave();
    conditions();
    cancel();
    interleave();
    guard();
    if (!test_failures)
        puts("fibers pass");
    TEST_END();
}
