/* The task pool behind the FreeRTOS shim in compat/. */
#pragma once
#include <stdint.h>
#include "../fiber.h"

/* Tasks at once. Each has a stack in the room (room.h). */
#ifndef SVC_TASKS
#define SVC_TASKS 2
#endif
/* The native stack of every task: 1.5 times Weather's measured peak and
 * 1.25 times its static bound (README.md, "Room on the Cardputer"). */
#ifndef SVC_TASK_STACK
#define SVC_TASK_STACK 6144
#endif
/* The largest stack a release service may ask for. Release sizes count
 * ESP-IDF's lwIP and mbedTLS frames, so a request up to this gets the
 * native stack above. A larger one is refused. */
#ifndef SVC_TASK_ASK
#define SVC_TASK_ASK 10240
#endif

/* Step every task that can run. Returns how many are still alive. */
unsigned svc_tasks_step(uint32_t now);
/* As s3_fiber_due over all live tasks. */
uint32_t svc_tasks_due(uint32_t now);
const s3_fiber_t *svc_task(unsigned index);
