/* The task pool behind the FreeRTOS shim in compat/. */
#pragma once
#include <stdint.h>
#include "../fiber.h"

#ifndef SVC_TASKS
#define SVC_TASKS 2
#endif
#ifndef SVC_TASK_STACK
#define SVC_TASK_STACK 10240
#endif

/* Step every task that can run. Returns how many are still alive. */
unsigned svc_tasks_step(uint32_t now);
/* As s3_fiber_due over all live tasks. */
uint32_t svc_tasks_due(uint32_t now);
const s3_fiber_t *svc_task(unsigned index);
