/* The first two bytes of Torch's state. Only the official package may
 * get a hardware backlight. After open the host changes V1 to PWM.
 * Older systems leave V1 alone and the app dims the pixels instead. */
#pragma once
#include <stdint.h>

enum { TORCH_V1 = 1, TORCH_PWM = 2, TORCH_MAX = 10 };
typedef struct {
    uint8_t version;
    uint8_t level; /* 0 is dark, 1 to 10 are the steps in Settings. */
} torch_light_t;
