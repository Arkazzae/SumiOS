#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A fixed array in dispatch order. Each callback runs to completion on
 * the caller's stack. Times are milliseconds modulo 2^32. */
typedef struct {
    void (*run)(void *context, uint32_t now);
    uint32_t due, period;
    bool armed;
} s3_task_t;

typedef struct {
    uint32_t boundary, ms;
} s3_clock_t;

/* Sample at least once per CCOUNT revolution. boundary stays on the last
 * whole millisecond so time spent in callbacks counts towards the next. */
uint32_t s3_clock_update(s3_clock_t *clock, uint32_t cycles, uint32_t per_ms);
/* Round an SDK draw deadline up to the next scheduler millisecond. */
uint32_t s3_draw_delay(int64_t now, int64_t deadline);

/* Zero period means once. Rearming replaces a pending deadline. */
bool s3_arm(s3_task_t *task, uint32_t now, uint32_t delay, uint32_t period);
void s3_cancel(s3_task_t *task);
void s3_run(s3_task_t *tasks, size_t count, void *context, uint32_t now);
/* Zero means ready, UINT32_MAX means no work scheduled. */
uint32_t s3_wait(const s3_task_t *tasks, size_t count, uint32_t now);
