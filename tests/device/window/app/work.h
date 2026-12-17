/* The loop that is timed both inside an app and inside the system. */
#pragma once

#include <stdint.h>

/* A grey ramp in RGB565, 512 bytes, kept in flash. */
extern const uint16_t work_grey[256];

/* Looks up n bytes in work_grey, writes the colours to dst and returns their sum. */
uint32_t work(uint16_t *dst, const uint8_t *src, uint32_t n);
