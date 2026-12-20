#pragma once

#include <stdint.h>

/* The backlight's load switch needs a low PWM frequency and a minimum
 * pulse width. Full brightness holds the pin high for the whole period. */
enum { BACKLIGHT_BITS = 9, BACKLIGHT_HZ = 256, BACKLIGHT_LOWEST = 32 };

static inline unsigned backlight_duty(uint8_t level)
{
    unsigned range = (1u << BACKLIGHT_BITS) - BACKLIGHT_LOWEST;
    return level ? BACKLIGHT_LOWEST + (level * range + 127) / 255 : 0;
}
