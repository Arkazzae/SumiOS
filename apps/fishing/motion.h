/* Turns readings of the motion sensor into what the game asks: how strong a swing was, a jerk and
 * how far the device leans. Only this file knows how the sensor behaves. */
#pragma once

#include "cardos.h"

enum { MOTION_KEPT = 40 };

typedef struct {
    int64_t at;
    int16_t x, y, z;
} motion_reading_t;

typedef struct {
    motion_reading_t kept[MOTION_KEPT]; /* The newest is just before `next`. */
    uint8_t next, count;
    int32_t pitch; /* The last one, in 1/10 degree. */
    int32_t rest;  /* Where the pitch settles while nobody swings. */
} motion_t;

void motion_add(motion_t *m, const os_tilt_t *t, int64_t at);
void motion_forget(motion_t *m);

/* 0 for no swing, 1 to 1000 for a swing let go at `at`. */
int motion_swing(const motion_t *m, int64_t at);
/* True while a swing goes on. */
bool motion_swinging(const motion_t *m, int64_t at);
/* True when the device was jerked after `since`. A sensor stuck far from 1 g does not count. */
bool motion_jerk(const motion_t *m, int64_t since);
/* 0 is upright, more as the top leans back towards the player. 1/10 degree. */
int32_t motion_pitch(const motion_t *m);
/* How the device is held: the pitch it settles at, not moved by a swing or a jerk. */
int32_t motion_held(const motion_t *m);
/* How far the device leans back from `from`, -1000 to 1000. */
int motion_lean(const motion_t *m, int32_t from);
/* How far the rod is swung back from where it rests, in 1/10 degree. */
int32_t motion_rod(const motion_t *m);
