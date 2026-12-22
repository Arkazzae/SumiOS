/* The task pool behind the FreeRTOS shim in compat/. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../fiber.h"

/* Tasks at once. The first SVC_ROOM_STACKS have a static stack in the
 * room (room.h); the others borrow theirs. */
#ifndef SVC_TASKS
#define SVC_TASKS 2
#endif
/* The native stack of every task: 1.5 times the deepest measured peak,
 * the update check's 6,672 (README.md, "Room on the Cardputer"). */
#ifndef SVC_TASK_STACK
#define SVC_TASK_STACK 10240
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
/* While held no new task starts, except those whose function is `except`
 * (NULL for none): xTaskCreatePinnedToCore answers pdFAIL. What runs goes on. */
void svc_tasks_hold(bool hold, void (*except)(void *));
/* Whether they are held now. Their memory may be lent then (../arena.h), and
 * no service has a network. */
bool svc_tasks_held(void);
/* Cancels every task that runs. Returns how many still live; they end at
 * their next steps, which svc_tasks_step gives them as usual. */
unsigned svc_tasks_end(void);
/* The fiber behind a handle from xTaskCreatePinnedToCore, so a caller can
 * lease memory for a task that has not run yet. */
struct svc_task;
s3_fiber_t *svc_task_fiber(struct svc_task *task);
