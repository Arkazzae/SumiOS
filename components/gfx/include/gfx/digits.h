/* How the digits behind gfx_number are stored. tools/font/digits.py makes them. */
#pragma once

#include "gfx/path.h"

typedef struct {
    gfx_icon_t outline; /* 280 units are the size of the type, the baseline is at 212. */
    uint16_t character;
    int16_t left, advance; /* In 1/4096 of the size. */
} gfx_digit_t;

enum { GFX_DIGITS = 18 };
extern const gfx_digit_t gfx_digits[GFX_DIGITS];
