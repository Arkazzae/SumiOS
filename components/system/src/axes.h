/* From the axes of the motion sensor to those of os_tilt. Pure, so it is tested on a computer.
 *
 * The chip lies with its x to the right of the screen, its y up the screen and its z out of it,
 * and it feels gravity as up. Down is the opposite, and the screen's y and z point the other way:
 * x turns around, y and z keep their sign. Sources and the check are in docs/hardware.md. */
#pragma once

#include "board/motion.h"
#include "cardos/system.h"

/* Thousandths of gravity from readings where MOTION_G is one. */
static inline int16_t milli_g(int v)
{
    return (int16_t)(v * 1000 / MOTION_G);
}

static inline os_tilt_t tilt_from_chip(const int16_t chip[3])
{
    return (os_tilt_t){milli_g(-chip[0]), milli_g(chip[1]), milli_g(chip[2])};
}
