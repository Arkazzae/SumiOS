/* The battery, measured through a divider of 2.0 on GPIO10. */
#pragma once

#include <stdint.h>

void battery_start(void);

/* Percent of charge, averaged over a few readings. It moves only when the reading has moved by more
 * than 1, so the number on the screen does not flicker. Takes well under a millisecond. */
uint8_t battery_percent(void);
