/* The loader owns these allocations from before mapping the app until its task is gone. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "package.h"

enum { APP_STACK = 12 * 1024 };

typedef struct {
    uint8_t *layer, *stack, *values, *memory;
    bool compact;
    void *blocks[4]; /* Only allocation bases may be freed. */
} app_ram_t;

bool app_ram_compact(const os_package_t *p);

/* Total bytes including alignment, or zero for an invalid request. */
uint32_t app_ram_need(uint32_t memory, bool compact);

void app_ram_free(app_ram_t *ram);

/* For an immediate switch, detach a full RGB565 layer and release everything else. */
void *app_ram_detach(app_ram_t *ram);

/* Takes an empty descriptor and an optional detached layer. On failure releases both. */
bool app_ram_reuse(app_ram_t *ram, uint32_t memory, bool compact, void *layer);
