#include "test.h"
#include "../scheduler.h"

typedef struct {
    s3_task_t tasks[3];
    unsigned first, second, last;
} fixture_t;

static void first(void *context, uint32_t now)
{
    fixture_t *f = context;
    ++f->first;
    /* A continuously ready task may replace itself and wake a later slot. */
    CHECK(s3_arm(f->tasks, now, 0, 0));
    CHECK(s3_arm(f->tasks + 2, now, 0, 0));
}

static void second(void *context, uint32_t now)
{
    fixture_t *f = context;
    (void)now;
    if (++f->second == 2)
        s3_cancel(f->tasks + 1);
}

static void last(void *context, uint32_t now)
{
    fixture_t *f = context;
    (void)now;
    CHECK(!f->tasks[2].armed);
    CHECK_EQ(++f->last, f->first);
    if (f->last == 2)
        s3_cancel(f->tasks);
}

static void deadlines(void)
{
    fixture_t f = {.tasks = {{.run = first}, {.run = second}, {.run = last}}};
    s3_task_t *t = f.tasks;
    CHECK_EQ(s3_wait(t, 3, 0), UINT32_MAX);
    CHECK(!s3_arm(&(s3_task_t){0}, 0, 1, 0));
    CHECK(s3_arm(t + 1, UINT32_MAX - 2, 4, 10)); /* due at 1 */
    CHECK(!s3_arm(t + 1, 0, UINT32_MAX, 0));
    CHECK(!s3_arm(t + 1, 0, 0, UINT32_MAX));
    CHECK_EQ(s3_wait(t, 3, UINT32_MAX), 2);
    s3_run(t, 3, &f, 0);
    CHECK_EQ(f.second, 0);
    CHECK_EQ(s3_wait(t, 3, 34), 0);
    s3_run(t, 3, &f, 34);
    CHECK_EQ(f.second, 1);
    CHECK_EQ(s3_wait(t, 3, 34), 7); /* skip missed periods without drift */
    CHECK(s3_arm(t, 34, 3, 0));
    CHECK_EQ(s3_wait(t, 3, 34), 3);
    s3_run(t, 3, &f, 41);
    CHECK_EQ(f.first, 1);
    CHECK_EQ(f.second, 2);
    CHECK_EQ(f.last, 1);
    CHECK_EQ(s3_wait(t, 3, 41), 0);
    s3_run(t, 3, &f, 41);
    CHECK_EQ(f.first, 2);
    CHECK_EQ(f.last, 2);
    CHECK_EQ(s3_wait(t, 3, 41), UINT32_MAX);
}

static void elapsed(void)
{
    const unsigned rates[] = {40000, 80000, 160000, 240000};
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t rate = rates[i], base = UINT32_MAX - rate / 2;
        s3_clock_t clock = {.boundary = base, .ms = UINT32_MAX - 1};
        CHECK_EQ(s3_clock_update(&clock, base + rate - 1, rate), UINT32_MAX - 1);
        CHECK_EQ(s3_clock_update(&clock, base + rate, rate), UINT32_MAX);
        CHECK_EQ(s3_clock_update(&clock, base + 5 * rate + 37, rate), 3);
        CHECK_EQ(clock.boundary, base + 5 * rate);
        CHECK_EQ(s3_clock_update(&clock, base + 6 * rate, rate), 4);
    }
}

int main(void)
{
    deadlines();
    elapsed();
    CHECK_EQ(s3_draw_delay(123, 122), 0);
    CHECK_EQ(s3_draw_delay(123, 123), 0);
    CHECK_EQ(s3_draw_delay(123, 124), 1);
    CHECK_EQ(s3_draw_delay(123, 33123), 33);
    CHECK_EQ(s3_draw_delay(123, 33124), 34);
    CHECK_EQ(s3_draw_delay(1, INT64_MAX), INT32_MAX);
    TEST_END();
}
