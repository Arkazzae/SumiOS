/* What the probe package leaves in its memory. */
#pragma once
#include <stdint.h>

enum { PROBE_OPENED = 0x50524f42 };

typedef struct {
    uint32_t state, mode, accepted, opened;
} probe_t;
