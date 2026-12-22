#include "tasks.h"
#include "room.h"
#include "freertos/task.h"

struct svc_task {
    s3_fiber_t fiber;
    TaskFunction_t fn;
    void *arg;
};

static struct svc_task tasks[SVC_TASKS];
/* While held, only the function in spared may start (tasks.h). */
static TaskFunction_t spared;
static bool held;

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
    /* A held pool refuses before it touches a slot, a stack or a lease. */
    if (!fn || stack > SVC_TASK_ASK || (held && fn != spared))
        return pdFAIL;
    for (unsigned i = 0; i < SVC_TASKS; ++i) {
        struct svc_task *t = &tasks[i];
        /* A broken stack stays out of use until reset. */
        if (alive(t) || t->fiber.state == S3_FIBER_BROKEN)
            continue;
        /* The first stacks are static. The others are borrowed and go
         * back when the task ends. */
        uint8_t *room = i < SVC_ROOM_STACKS ? svc_room_stack(i)
                                            : svc_room_lease(&t->fiber, SVC_TASK_STACK);
        if (!room)
            continue;
        t->fn = fn;
        t->arg = arg;
        if (!s3_fiber_start(&t->fiber, room, SVC_TASK_STACK, run, t)) {
            if (i >= SVC_ROOM_STACKS)
                svc_room_return(room);
            return pdFAIL;
        }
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

void svc_tasks_hold(bool hold, TaskFunction_t except)
{
    held = hold;
    spared = except;
}

bool svc_tasks_held(void)
{
    return held;
}

unsigned svc_tasks_end(void)
{
    unsigned live = 0;
    for (unsigned i = 0; i < SVC_TASKS; ++i)
        if (alive(&tasks[i])) {
            s3_fiber_cancel(&tasks[i].fiber);
            ++live;
        }
    return live;
}

unsigned svc_tasks_step(uint32_t now)
{
    unsigned live = 0;
    for (unsigned i = 0; i < SVC_TASKS; ++i) {
        s3_fiber_state_t state = s3_fiber_step(&tasks[i].fiber, now);
        live += state == S3_FIBER_PARKED || state == S3_FIBER_READY;
        /* What an ended task still holds goes back before the slot is reused. */
        if (state == S3_FIBER_DONE || state == S3_FIBER_BROKEN)
            svc_room_forget(&tasks[i].fiber);
    }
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

s3_fiber_t *svc_task_fiber(TaskHandle_t task)
{
    return task ? &task->fiber : NULL;
}

const s3_fiber_t *svc_task(unsigned index)
{
    return index < SVC_TASKS ? &tasks[index].fiber : NULL;
}
