/* One detector per device. The screen only reads it. */
#pragma once
#include "sumios/devices.h"
#include "sumios/system.h"

typedef struct {
    uint32_t date, count, background, paused;
} steps_record_t;

typedef struct {
    steps_record_t record;
    int64_t sample, last_step, low, check;
    int gravity;
    bool sensor, dirty, unsaved;
} steps_t;

static inline bool steps_running(const steps_t *a, bool foreground)
{
    return !a->record.paused && (foreground || a->record.background);
}

static inline void steps_day(steps_t *a, int64_t now)
{
    if (now < a->check)
        return;
    a->check = now + 1000000;
    os_time_t t;
    if (!os_time(&t))
        return;
    uint32_t date = (uint32_t)t.year * 10000 + t.month * 100 + t.day;
    if (a->record.date != date) {
        if (a->record.date)
            a->record.count = 0;
        a->record.date = date;
        a->dirty = true;
    }
}

static inline bool steps_change(steps_t *a, int action)
{
    switch (action) {
    case OS_STEPS_READ:
        return true;
    case OS_STEPS_BACKGROUND:
        a->record.background = !a->record.background;
        break;
    case OS_STEPS_PAUSE:
        a->record.paused = !a->record.paused;
        break;
    case OS_STEPS_RESET:
        a->record.count = 0;
        break;
    default:
        return false;
    }
    a->gravity = 0;
    a->low = 0;
    a->dirty = true;
    return true;
}

static inline os_steps_t steps_status(const steps_t *a)
{
    return (os_steps_t){a->record.count, a->record.background, a->record.paused, a->sensor,
                        a->unsaved};
}

/* Squared magnitude in mg². Require a trough before the impact, with
 * hysteresis around a moving baseline. Ignore gaps and repeated peaks. */
static inline void steps_sample(steps_t *a, const os_tilt_t *t, int64_t now)
{
    steps_day(a, now);
    a->sensor = t != NULL;
    if (!t || now - a->sample > 250000) {
        a->gravity = 0;
        a->low = 0;
    }
    a->sample = now;
    if (!t)
        return;
    uint32_t power = (uint32_t)(t->x * t->x) + (uint32_t)(t->y * t->y) + (uint32_t)(t->z * t->z);
    int g = power > 9000000 ? 9000000 : (int)power;
    if (!a->gravity)
        a->gravity = g;
    a->gravity += (g - a->gravity) / 16;
    if (g < a->gravity - 160000)
        a->low = now;
    if (g > a->gravity + 220000 && a->low) {
        if (now - a->low <= 480000 && now - a->last_step >= 280000 && a->record.count < 999999) {
            ++a->record.count;
            a->dirty = true;
            a->last_step = now;
        }
        a->low = 0;
    }
}
