#include "system/steps.h"
#include "system/awake.h"
#include "test.h"

static unsigned day;

bool os_time(os_time_t *t)
{
    *t = (os_time_t){.year = 2026, .month = 12, .day = day};
    return day != 0;
}

static int64_t tick;
static void sample(steps_t *counter, bool foreground, int y, int z)
{
    tick += 25000;
    if (steps_running(counter, foreground))
        steps_sample(counter, &(os_tilt_t){0, y, z}, tick);
}

static void stride(steps_t *counter, bool foreground)
{
    for (int i = 0; i < 20; ++i)
        sample(counter, foreground, i == 6 ? 800 : i == 10 ? 1250 : 1000, 0);
}

int main(void)
{
    steps_t counter = {0};
    stride(&counter, false);
    CHECK_EQ(counter.record.count, 0);
    stride(&counter, true);
    CHECK_EQ(counter.record.count, 1);
    CHECK(steps_change(&counter, OS_STEPS_BACKGROUND));
    awake_t screen = {0};
    awake_facts_t facts = {.off = 30000000};
    int64_t next;
    for (int i = 0; i < 120; ++i) {
        stride(&counter, i < 3);
        awake_at(&screen, tick, &facts, &next);
    }
    CHECK_EQ(screen.state, AWAKE_DARK);
    CHECK_EQ(next, INT64_MAX);
    CHECK_EQ(counter.record.count, 121);
    day = 12;
    for (int i = 0; i < 100; ++i)
        sample(&counter, false, 0, 1000 + (i % 7) - 3);
    CHECK_EQ(counter.record.count, 121);
    CHECK_EQ(counter.record.date, 20261212);
    /* A missed sample invalidates a previous trough. A quick second peak
     * during the same step does not count twice. */
    sample(&counter, false, 0, 810);
    steps_sample(&counter, NULL, tick);
    sample(&counter, false, 0, 1200);
    CHECK_EQ(counter.record.count, 121);
    for (int i = 0; i < 60; ++i)
        sample(&counter, false, 0, 1000);
    for (int i = 0; i < 2; ++i) {
        sample(&counter, false, 0, 810);
        sample(&counter, false, 0, 1200);
    }
    CHECK_EQ(counter.record.count, 122);
    steps_t restarted = {.record = counter.record};
    stride(&restarted, false);
    CHECK_EQ(restarted.record.count, 123);
    CHECK(steps_change(&restarted, OS_STEPS_PAUSE));
    stride(&restarted, false);
    stride(&restarted, true);
    CHECK_EQ(restarted.record.count, 123);
    CHECK(steps_change(&restarted, OS_STEPS_PAUSE));
    day++;
    stride(&restarted, false);
    CHECK_EQ(restarted.record.count, 1);
    CHECK(steps_change(&restarted, OS_STEPS_BACKGROUND));
    CHECK(!steps_running(&restarted, false));
    CHECK(steps_running(&restarted, true));
    TEST_END();
}
