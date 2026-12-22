#pragma once

/* The internal RAM that holds data, as tools/ram/plan.py lists it for this
 * chip: the ranges without the holes and the resident code. */
#include "ram_plan.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Whether the bytes lie whole in one range, on the data bus. None do not. */
static inline bool s3_ram_data(uintptr_t at, size_t size)
{
#define S3_RAM_HOLDS(start, end) || (at >= (start) && at < (end) && size <= (end) - at)
    return size && (false RAM_DATA_RANGES(S3_RAM_HOLDS));
#undef S3_RAM_HOLDS
}
