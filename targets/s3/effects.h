#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool s3_effect_pending(void);
void s3_effect_clear(void);
void s3_effect_fill(int16_t *samples, size_t count);
