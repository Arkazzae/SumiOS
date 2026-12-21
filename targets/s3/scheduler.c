#include "scheduler.h"
#ifdef S3_GUARD
#include "crash.h"
#endif

uint32_t s3_clock_update(s3_clock_t *clock, uint32_t cycles, uint32_t per_ms)
{
    uint32_t elapsed = (cycles - clock->boundary) / per_ms;
    clock->boundary += elapsed * per_ms;
    clock->ms += elapsed;
    return clock->ms;
}

uint32_t s3_draw_delay(int64_t now, int64_t deadline)
{
    if (deadline <= now)
        return 0;
    uint64_t delta = (uint64_t)deadline - (uint64_t)now;
    if (delta > (uint64_t)INT32_MAX * 1000)
        return INT32_MAX;
    return (delta + 999) / 1000;
}

bool s3_arm(s3_task_t *task, uint32_t now, uint32_t delay, uint32_t period)
{
    if (!task->run || delay > INT32_MAX || period > INT32_MAX)
        return false;
    task->due = now + delay;
    task->period = period;
    task->armed = true;
    return true;
}

void s3_cancel(s3_task_t *task)
{
    task->armed = false;
}

void s3_run(s3_task_t *tasks, size_t count, void *context, uint32_t now)
{
    /* One pass bounds work even if a callback requeues itself immediately.
     * Advance before calling so the callback can replace or cancel itself. */
    for (size_t i = 0; i < count; ++i) {
        s3_task_t *t = &tasks[i];
        uint32_t late = now - t->due;
        if (!t->armed || late > INT32_MAX)
            continue;
        if (t->period)
            t->due = now + t->period - late % t->period;
        else
            s3_cancel(t);
#ifdef S3_GUARD
        S3_KEPT->run.task = i + 1;
#endif
        t->run(context, now);
    }
#ifdef S3_GUARD
    S3_KEPT->run.task = 0;
#endif
}

uint32_t s3_wait(const s3_task_t *tasks, size_t count, uint32_t now)
{
    uint32_t wait = UINT32_MAX;
    for (size_t i = 0; i < count; ++i) {
        if (!tasks[i].armed)
            continue;
        uint32_t delay = tasks[i].due - now;
        if (delay > INT32_MAX)
            return 0;
        if (delay < wait)
            wait = delay;
    }
    return wait;
}
