#include "ui/spring.h"

#include <math.h>

/* Response 0.38 s and damping ratio 0.86: the decay rate zeta * omega and the damped frequency,
 * per second, with omega = 2 pi / 0.38. */
#define DECAY 14.21984f
#define FREQUENCY 8.437558f
#define SETTLE 2048.0f
#define PER_FREQUENCY (1.0f / FREQUENCY)
#define PER_DECAY (1.0f / DECAY)

/* Offset from the target and speed, `t` seconds after the start. */
static void state(const ui_spring_t *s, float t, float *offset, float *speed)
{
    float d = s->offset, v = s->speed;
    float e = expf(-DECAY * t), c = cosf(FREQUENCY * t), n = sinf(FREQUENCY * t);
    *offset = e * (d * c + (v + DECAY * d) * PER_FREQUENCY * n);
    float pull = (DECAY * DECAY + FREQUENCY * FREQUENCY) * d;
    *speed = e * (v * c - (DECAY * v + pull) * PER_FREQUENCY * n);
}

static float seconds(const ui_spring_t *s, int64_t now)
{
    /* Only called before the spring settles, at most a minute after the start. */
    return now > s->start ? (float)(int32_t)(now - s->start) * 1e-6f : 0.0f;
}

void ui_spring_rest(ui_spring_t *s, float position)
{
    *s = (ui_spring_t){.start = INT64_MIN, .settled = INT64_MIN, .target = position};
}

void ui_spring_to(ui_spring_t *s, float target, int64_t now)
{
    float offset = 0, speed = 0;
    if (now < s->settled)
        state(s, seconds(s, now), &offset, &speed);
    offset += s->target - target;

    /* The offset never leaves the envelope e^(-DECAY t) * reach, so past `wait` it stays within
     * 1/SETTLE of the target. */
    float reach = fabsf(offset) + fabsf(speed + DECAY * offset) * PER_FREQUENCY;
    float wait = reach * SETTLE > 1.0f ? logf(reach * SETTLE) * PER_DECAY : 0.0f;
    int32_t us = wait < 60.0f ? (int32_t)ceilf(wait * 1e6f) : 60000000;
    *s = (ui_spring_t){
        .start = now,
        .settled = now > INT64_MAX - us ? INT64_MAX : now + us,
        .target = target,
        .offset = offset,
        .speed = speed,
    };
}

float ui_spring_at(const ui_spring_t *s, int64_t now)
{
    if (now >= s->settled)
        return s->target;
    float offset, speed;
    state(s, seconds(s, now), &offset, &speed);
    return s->target + offset;
}

bool ui_spring_settled(const ui_spring_t *s, int64_t now)
{
    return now >= s->settled;
}
