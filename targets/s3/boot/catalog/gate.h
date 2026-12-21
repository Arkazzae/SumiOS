#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../loader/image.h"

/* Which packages may run, until apps run in their own memory. A package
 * runs if it is pinned in the firmware, or if the stored list of official
 * packages names its SHA-256 and size under the id in its header. */
typedef enum {
    GATE_PINNED,   /* Its bytes are those of a package built into the firmware. */
    GATE_OFFICIAL, /* On the list, under its own id. */
    GATE_FOREIGN,  /* Not on the list. */
    GATE_OTHER_ID, /* On the list, but under another id. */
} gate_t;

/* `pins` are the firmware's packages. `listed` looks the SHA-256 and size
 * up in the stored list and gives the id it names there. */
gate_t s3_gate(const uint8_t sha256[32], uint32_t size, const char *id, const image_t *pins,
               unsigned count, bool (*listed)(const uint8_t *, uint32_t, char *));

static inline bool s3_gate_open(gate_t g)
{
    return g == GATE_PINNED || g == GATE_OFFICIAL;
}
