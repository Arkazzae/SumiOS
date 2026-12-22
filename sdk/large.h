/* What the `memory` word of an app's table asks for, see OS_LARGE in sumios/app.h. Every system and
 * the stage read the word here, and tools/apps/build.py has the same rule. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sumios/app.h"

typedef struct {
    uint32_t state; /* What open(), close(), key() and draw() get. */
    uint32_t block; /* What os_memory() gives, 0 for an app that is not large. */
} os_asks_t;

/* False if no system gives that. A plain number of bytes would have to be 2 MB to pass for a block
 * of OS_BLOCK_MIN, so a structure that is too large stays an app that asks for too much. In the word of a large app the bits 14, 15 and 24 to 31
 * mean nothing yet, and one of them is always more than the limits. Keep refusing them, so that a
 * later system can use them. */
static inline bool os_asks(uint32_t memory, os_asks_t *out)
{
    out->block = (memory >> 16) * 1024;
    out->state = out->block ? memory & 0xFFFF : memory;
    return out->block ? out->state <= OS_STATE_MAX && out->block >= OS_BLOCK_MIN &&
                            out->block <= OS_BLOCK_MAX
                      : out->state <= OS_MEMORY_MAX;
}
