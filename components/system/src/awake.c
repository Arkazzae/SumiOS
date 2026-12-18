#include "system/awake.h"

/* panel_backlight starts each level from 1 at the lowest duty that still lights the panel. */
enum { LOWEST = 1 };

awake_state_t awake_at(awake_t *a, int64_t now, const awake_facts_t *f, int64_t *next)
{
    int64_t dim = INT64_MAX, dark = INT64_MAX;
    if (f->off != INT64_MAX) {
        dim = (f->off - AWAKE_DIM_US) << f->game;
        dark = f->off << f->game;
    }
    if (f->held > now)
        a->since = now;
    else if (f->held > a->since)
        a->since = f->held;
    *next = INT64_MAX;
    if (a->state == AWAKE_DARK)
        return AWAKE_DARK;
    int64_t quiet = now - a->since;
    a->state = quiet >= dark ? AWAKE_DARK : quiet >= dim ? AWAKE_DIMMED : AWAKE_LIT;
    if (f->held > now)
        *next = f->held;
    else if (a->state != AWAKE_DARK && dark != INT64_MAX)
        *next = a->since + (a->state == AWAKE_LIT ? dim : dark);
    return a->state;
}

bool awake_key(awake_t *a, os_key_t key, int64_t now)
{
    if (awake_touch(a, now)) {
        a->waking = key.kind == OS_RELEASE ? 0 : key.code;
        return false;
    }
    if (key.code != a->waking)
        return true;
    /* Its release ends the stroke, and so does a new press when that release was lost. */
    if (key.kind != OS_REPEAT)
        a->waking = 0;
    return key.kind == OS_PRESS;
}

bool awake_touch(awake_t *a, int64_t now)
{
    bool dark = a->state == AWAKE_DARK;
    a->since = now;
    a->state = AWAKE_LIT;
    return dark;
}

uint8_t awake_level(awake_state_t state, uint8_t full)
{
    if (state == AWAKE_DIMMED)
        return full / 4 > LOWEST ? full / 4 : LOWEST;
    return state == AWAKE_LIT ? full : 0;
}
