#pragma once
#include <stdbool.h>
#include <stdint.h>
/* The caller lends four LCD scanlines. The upper boot image stays in place
 * when only the hint changes. */
enum { QUICK_LINES = 4, QUICK_WORDS = 240 * QUICK_LINES };
bool quick_draw(uint16_t *stripe, int state, bool guest);
