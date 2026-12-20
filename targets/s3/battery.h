#pragma once

#include <stdint.h>

/* Zero-initialise once. After S3_ADC_PENDING wait at least the number
 * of milliseconds returned by s3_battery_delay before the next step. */
typedef struct {
    uint32_t power, gates, clocks, reset, gain;
    unsigned sum, count, pending;
    int millivolts; /* Estimate at the divider input, zero for an invalid conversion. */
} s3_battery_t;

enum { S3_ADC_PENDING = -2, S3_NO_BATTERY = -1 };
unsigned s3_battery_delay(const s3_battery_t *b);
int s3_battery_step(s3_battery_t *b, int shown);
/* Cancel any pending burst. The next step starts with a fresh accumulator. */
void s3_battery_yield(void);
