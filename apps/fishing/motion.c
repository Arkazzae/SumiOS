#include <math.h>
#include <stdlib.h>

#include "motion.h"

/* The numbers of the feel, to tune on the device. Accelerations are in 1/1000 g, angles in 1/10
 * degree, times in microseconds. The sensor ends at 2 g on each axis, so a hard swing is cut off;
 * a swing is measured by how long and how far the total stays away from 1 g. */
enum {
    SWING_TIME = 250000, /* Before letting go, what counts. */
    READING_GAP = 50000, /* A longer gap between readings counts as this. */
    SWING_LEAST = 60,    /* g times ms away from 1 g. Carrying the device about stays below. */
    SWING_MOST = 300,    /* The longest throw. */
    SWINGING = 350,      /* A reading this far from 1 g is part of a swing. */
    JERK = 550,          /* A reading this far from 1 g after one closer is a jerk. */
    LEAN_DEAD = 60,      /* Leaning this little does nothing. */
    LEAN_FULL = 300,     /* Full speed from here. */
    REST_TIME = 1500000, /* The rod settles back to where the device is held. */
    ROD_MOST = 450,
};

/* How far the total is from 1 g. */
static int32_t away(const motion_reading_t *r)
{
    int64_t sum = (int64_t)r->x * r->x + (int64_t)r->y * r->y + (int64_t)r->z * r->z;
    return abs((int32_t)sqrtf((float)sum) - 1000);
}

static const motion_reading_t *reading(const motion_t *m, int back)
{
    return &m->kept[(m->next + MOTION_KEPT - 1 - back) % MOTION_KEPT];
}

static int32_t turn(int32_t a)
{
    return a > 1800 ? a - 3600 : a < -1800 ? a + 3600 : a;
}

void motion_add(motion_t *m, const os_tilt_t *t, int64_t at)
{
    int64_t since = m->count ? at - reading(m, 0)->at : REST_TIME;
    m->kept[m->next] = (motion_reading_t){at, t->x, t->y, t->z};
    m->next = (uint8_t)((m->next + 1) % MOTION_KEPT);
    m->count += m->count < MOTION_KEPT;
    m->pitch = (int32_t)lroundf(atan2f(t->z, t->y) * 572.958f);
    if (since >= REST_TIME || since < 0)
        m->rest = m->pitch;
    else
        m->rest += (int32_t)(turn(m->pitch - m->rest) * since / REST_TIME);
    m->rest = turn(m->rest);
}

void motion_forget(motion_t *m)
{
    m->count = 0;
}

int motion_swing(const motion_t *m, int64_t at)
{
    int64_t sum = 0;
    for (int i = 0; i + 1 < m->count; i++) {
        const motion_reading_t *r = reading(m, i), *before = reading(m, i + 1);
        if (r->at > at)
            continue;
        if (r->at <= at - SWING_TIME)
            break;
        int64_t gap = r->at - before->at;
        sum += away(r) * (gap < READING_GAP ? gap : READING_GAP);
    }
    int64_t strength = (sum / 1000000 - SWING_LEAST) * 1000 / (SWING_MOST - SWING_LEAST);
    return strength <= 0 ? 0 : strength > 1000 ? 1000 : (int)strength;
}

bool motion_swinging(const motion_t *m, int64_t at)
{
    for (int i = 0; i < m->count && reading(m, i)->at > at - SWING_TIME; i++) {
        if (away(reading(m, i)) > SWINGING)
            return true;
    }
    return false;
}

bool motion_jerk(const motion_t *m, int64_t since)
{
    for (int i = 0; i + 1 < m->count && reading(m, i)->at > since; i++) {
        if (away(reading(m, i)) > JERK && away(reading(m, i + 1)) <= JERK)
            return true;
    }
    return false;
}

int32_t motion_pitch(const motion_t *m)
{
    return m->pitch;
}

int32_t motion_held(const motion_t *m)
{
    return m->rest;
}

int motion_lean(const motion_t *m, int32_t from)
{
    int32_t d = turn(m->pitch - from), size = abs(d) - LEAN_DEAD;
    if (size <= 0)
        return 0;
    size = size < LEAN_FULL - LEAN_DEAD ? size * 1000 / (LEAN_FULL - LEAN_DEAD) : 1000;
    return d < 0 ? -size : size;
}

int32_t motion_rod(const motion_t *m)
{
    int32_t d = turn(m->pitch - m->rest);
    return d > ROD_MOST ? ROD_MOST : d < -ROD_MOST ? -ROD_MOST : d;
}
