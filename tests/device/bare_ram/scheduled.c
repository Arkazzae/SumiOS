/* Same entry and measurement objects as the direct build. */
#include "scheduler.h"

extern void measure_buffers(void);

static void benchmark(void *context, uint32_t now)
{
    (void)context;
    (void)now;
    measure_buffers();
}

void probe(void)
{
    s3_task_t task = {.run = benchmark};
    s3_arm(&task, 0, 0, 0);
    s3_run(&task, 1, NULL, 0);
}
