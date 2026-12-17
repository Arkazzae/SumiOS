/* The spring every movement follows: a response of 0.38 s and a damping ratio of 0.86.
 *
 * It is a closed formula of time, so it does not depend on the frame rate. A new target redirects
 * it from its current position and speed. Positions are in any unit; it counts as settled once it
 * cannot move more than 1/2048 of one, which is far below a pixel for apps, rows and changes from
 * 0 to 1. Times are in microseconds. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int64_t start;   /* When the last target was set. */
    int64_t settled; /* From this time on the position is the target. */
    float target;
    float offset; /* Position minus target at `start`. */
    float speed;  /* Units per second at `start`. */
} ui_spring_t;

/* At rest at `position`. */
void ui_spring_rest(ui_spring_t *s, float position);

/* Sets a new target at time `now`, keeping the position and speed the spring has then. */
void ui_spring_to(ui_spring_t *s, float target, int64_t now);

/* Exactly the target once settled. Times before the last redirect count as that moment. */
float ui_spring_at(const ui_spring_t *s, int64_t now);

bool ui_spring_settled(const ui_spring_t *s, int64_t now);
