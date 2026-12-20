/* The motion sensor, a BMI270. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { MOTION_G = 16384 }; /* A reading of one gravity. The range is 2 g. */

/* Wakes it up, loads its program and waits for the first reading, about 280 ms. False when it does
 * not answer. */
bool motion_start(void);

/* What it feels, in the axes of the chip: x, y, z. Gravity reads as up, so lying flat on its back
 * the chip gives 0, 0, MOTION_G. False when it does not answer. */
bool motion_read(int16_t out[3]);
bool motion_turn(int16_t out[3]);

/* Puts it back to sleep. */
void motion_stop(void);
