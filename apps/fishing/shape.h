/* Outlines worked out in whole numbers, so that every computer draws the same pixels. */
#pragma once

#include "sumios.h"

/* A point of a table, in 1/10 of a unit. */
typedef struct {
    int16_t x, y;
} tenth_t;

#define TENTH(v) ((int16_t)((v) * 10 + ((v) < 0 ? -0.5 : 0.5)))
#define P(x, y)  {TENTH(x), TENTH(y)}

/* A point worked out from a table, in 1/1000 of a unit. */
typedef struct {
    int32_t x, y;
} dot_t;

/* Where units go on the screen. */
typedef struct {
    gfx_fx_t x, y;    /* The place of 0, 0. */
    int32_t cos, sin; /* Of the turn, in 1/16384. */
    int32_t size;     /* 100 units, in 1/256 px. */
    bool flip;        /* Left and right change places before the turn. */
} frame_t;

enum { SHAPE_MAX = 72, ONE = 16384 };

/* `turn` is clockwise in 1/10 degree. */
frame_t frame_at(gfx_fx_t x, gfx_fx_t y, int32_t size, int32_t turn);

/* `angle` in 1/65536 of a turn, the result in 1/16384. */
int32_t shape_sin(int32_t angle);

/* Rounds to the nearest, halves away from zero. `b` is positive. */
int64_t shape_div(int64_t a, int64_t b);

/* Table points as dots, moved `dx` units to the left. */
int shape_dots(const tenth_t *p, int n, int32_t dx, dot_t *out);

/* A smooth line through the points with `steps` points between two of them. Returns the count. */
int shape_smooth(const dot_t *p, int n, bool closed, int steps, dot_t *out);

gfx_point_t shape_point(const frame_t *f, dot_t d);
/* A length of `milli` thousandths of a unit, in 1/256 px. */
gfx_fx_t shape_length(const frame_t *f, int32_t milli);

void shape_fill(gfx_surface_t *s, const frame_t *f, const dot_t *d, int n, gfx_ink_t ink);
void shape_line(gfx_surface_t *s, const frame_t *f, const dot_t *d, int n, gfx_fx_t width,
                gfx_ink_t ink);
