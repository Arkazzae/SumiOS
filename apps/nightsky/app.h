#pragma once
#include "../common/ui.h"
#include "motion.h"
#include "objects.h"

enum { MAP, FIND, PLACE, COORDS, ZERO, AIM, TIME, MENU, LOST };
enum { WEATHER = -1, CUSTOM = -2 };
typedef struct {
    int16_t city;
    uint8_t red, hidden, zoom;
    int32_t lat, lon;
} settings_t;

typedef struct {
    settings_t prefs;
    tracker_t tracker;
    sky_t sky;
    os_place_t place, weather;
    frame_t view;
    int mode, cursor, chosen, anchor, offset, minutes, day, old_offset;
    bool clock, plain, invalid, unsaved, answered, centered;
    int64_t computed, since;
    char query[32];
    int results[OBJECTS], count;
    /* The stars are expanded once from flash to avoid trig in the render loop. */
    int16_t xyz[ITEMS(stars)][3];
    int16_t vertices[VERTICES][2];
} night_t;

_Static_assert(sizeof(night_t) <= OS_MEMORY_MAX, "Use ordinary app memory");

static ray_t object(const night_t *a, int i)
{
    if (i < BODIES)
        return a->sky.body[i];
    const int16_t *p =
        i >= FIRST_FIGURE ? figures[i - FIRST_FIGURE].centre : a->xyz[named[i - BODIES].index];
    return project(a->sky.horizon, unit(direction(p)));
}
