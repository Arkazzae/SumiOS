#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "../loader/image.h"

/* Which packages may run, until apps run in their own memory. A package
 * runs only if its SHA-256 and size are official under the id in its
 * header. Two sources say so: the signed list in flash (update/official.h),
 * and a table the build may put next to the code. The table is only for
 * this check: nothing takes an order, a view or memory from it. */
typedef enum {
    GATE_OFFICIAL, /* In one of the two, under its own id. */
    GATE_FOREIGN,  /* In neither. */
    GATE_OTHER_ID, /* There, but under another id. */
} gate_t;

/* A row of the table. bind.py makes them from the packages of the build. */
typedef struct {
    char id[16];
    image_t pin;
} s3_known_t;

/* `known` has `count` rows, and may have none. `listed` looks the SHA-256
 * and size up in the stored list and gives the id it names there. */
gate_t s3_gate(const uint8_t sha256[32], uint32_t size, const char *id, const s3_known_t *known,
               unsigned count, bool (*listed)(const uint8_t *, uint32_t, char *));

/* Whether the table names this id at this size. */
bool s3_known_named(const s3_known_t *known, unsigned count, const char *id, uint32_t size);

static inline bool s3_gate_open(gate_t g)
{
    return g == GATE_OFFICIAL;
}
