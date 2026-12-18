/* The loader owns these allocations from before mapping the app until its task is gone. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { APP_STACK = 12 * 1024 };

typedef struct {
    uint8_t *layer, *stack, *values, *memory;
    void *blocks[4]; /* Only allocation bases may be freed. */
} app_ram_t;

/* Total bytes including alignment, or zero for an invalid request. */
uint32_t app_ram_need(uint32_t memory);

/* Takes an empty descriptor. On failure it owns nothing. */
bool app_ram_take(app_ram_t *ram, uint32_t memory);
void app_ram_free(app_ram_t *ram);

/* Only for an immediate switch. Detach the layer, releasing everything else.
 * The next take consumes the layer, even on failure. */
void *app_ram_detach(app_ram_t *ram);
bool app_ram_reuse(app_ram_t *ram, uint32_t memory, void *layer);
