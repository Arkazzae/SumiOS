#include "tasks.h"
#include "freertos/task.h"

struct svc_task {
    s3_fiber_t fiber;
    TaskFunction_t fn;
    void *arg;
};

static struct svc_task tasks[SVC_TASKS];
/* Apart from the control blocks, so an overflow past a canary cannot
 * reach the fiber the check reads. */
static uint8_t stacks[SVC_TASKS][SVC_TASK_STACK] __attribute__((aligned(16)));

static int run(void *arg)
{
    struct svc_task *t = arg;
    t->fn(t->arg);
    return 0;
}

static bool alive(const struct svc_task *t)
{
    return t->fiber.state == S3_FIBER_READY || t->fiber.state == S3_FIBER_PARKED;
}

BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack, void *arg,
                                   UBaseType_t priority, TaskHandle_t *handle, BaseType_t core)
{
    (void)name;
    (void)priority;
    (void)core;
    if (!fn || stack > SVC_TASK_STACK)
        return pdFAIL;
    for (unsigned i = 0; i < SVC_TASKS; ++i) {
        struct svc_task *t = &tasks[i];
        /* A broken stack stays out of use until reset. */
        if (alive(t) || t->fiber.state == S3_FIBER_BROKEN)
            continue;
        t->fn = fn;
        t->arg = arg;
        if (!s3_fiber_start(&t->fiber, stacks[i], sizeof stacks[i], run, t))
            return pdFAIL;
        if (handle)
            *handle = t;
        return pdPASS;
    }
    return pdFAIL;
}

void vTaskDelete(TaskHandle_t task)
{
    if (!task || &task->fiber == s3_fiber_self())
        s3_fiber_exit(0);
    s3_fiber_cancel(&task->fiber);
}

void vTaskDelay(TickType_t ticks)
{
    s3_fiber_sleep(ticks);
}

unsigned svc_tasks_step(uint32_t now)
{
    unsigned live = 0;
    for (unsigned i = 0; i < SVC_TASKS; ++i)
        live += s3_fiber_step(&tasks[i].fiber, now) == S3_FIBER_PARKED ||
                tasks[i].fiber.state == S3_FIBER_READY;
    return live;
}

uint32_t svc_tasks_due(uint32_t now)
{
    uint32_t due = UINT32_MAX;
    for (unsigned i = 0; i < SVC_TASKS; ++i) {
        uint32_t d = s3_fiber_due(&tasks[i].fiber, now);
        if (d < due)
            due = d;
    }
    return due;
}

const s3_fiber_t *svc_task(unsigned index)
{
    return index < SVC_TASKS ? &tasks[index].fiber : NULL;
}
