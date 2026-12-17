/* How full a lithium polymer cell is at a given voltage, lightly loaded. A common curve, not one
 * measured on this battery. */
#pragma once

#include <stdint.h>

/* Millivolts at 0, 10, 20 ... 100 percent: 22 bytes. */
static const uint16_t lipo_mv[11] = {3300, 3690, 3730, 3770, 3800, 3840,
                                     3870, 3950, 4020, 4110, 4200};

/* 0 to 100, in straight lines between the points. */
static inline int lipo_percent(int mv)
{
    if (mv <= lipo_mv[0])
        return 0;
    for (int i = 1; i < 11; i++)
        if (mv < lipo_mv[i])
            return (i - 1) * 10 + (mv - lipo_mv[i - 1]) * 10 / (lipo_mv[i] - lipo_mv[i - 1]);
    return 100;
}

/* What to show: the reading once it has moved by more than 1 from what is shown. */
static inline int lipo_steady(int shown, int reading)
{
    return reading > shown + 1 || reading < shown - 1 ? reading : shown;
}
