#pragma once
#include "sky.h"

typedef struct {
    frame_t view;
    ray_t bias, gravity, previous, rest;
    int64_t last, still;
    unsigned samples;
    bool ready, tracking, steady;
} tracker_t;

enum { SETTLE_US = 2000000, GAP_US = 150000 };
void sky_sample(tracker_t *t, os_tilt_t acc, const int16_t rate[3], int64_t now);
bool sky_align(tracker_t *t, ray_t target);
bool sky_aimable(const tracker_t *t, ray_t target);
