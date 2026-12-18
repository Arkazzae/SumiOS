#include "app_ram.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "sumios/app.h"
#include "values.h"

enum {
    CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT,
    LAYER = GFX_W * GFX_ROWS * 2,
    FIXED = LAYER + APP_STACK + VALUES_ROOM,
};

_Static_assert((LAYER | APP_STACK | VALUES_ROOM) % 16 == 0, "aligned app regions");

uint32_t app_ram_need(uint32_t memory)
{
    return memory > OS_MEMORY_MAX ? 0 : FIXED + ((memory + 15) & ~15u);
}

/* The far end of the largest free piece of memory. The system allocates a few bytes that it keeps
 * while an app is open, for saved values above all. At the near end they would lie behind the app's
 * block and cut the free memory in two once it is closed, until no large app fits any more. */
static void *far_end(uint32_t size)
{
    /* The heap looks only among pieces of at least the size with its header and alignment, rounded
     * up to a multiple of a sixteenth of the power of two below: a heap of 256 KB or less keeps 16
     * lists between two powers of two. So up to a sixteenth of the size stays free after it. */
    uint32_t largest = heap_caps_get_largest_free_block(CAPS), room = size + size / 16 + 64;
    void *near = largest > room ? heap_caps_malloc(largest, CAPS) : NULL;
    if (near) {
        void *smaller = heap_caps_realloc(near, largest - room, CAPS);
        if (!smaller)
            heap_caps_free(near); /* A failed realloc leaves the original allocation live. */
        near = smaller;
    }
    void *block = heap_caps_aligned_alloc(16, size, CAPS);
    if (near) {
        heap_caps_free(near);
        /* A radio task can take the room just made. Give up the preferred position before
         * refusing an app that still fits. */
        if (!block)
            block = heap_caps_aligned_alloc(16, size, CAPS);
    }
    return block;
}

void app_ram_free(app_ram_t *ram)
{
    for (int i = 3; i >= 0; i--)
        if (ram->blocks[i])
            heap_caps_free(ram->blocks[i]);
    *ram = (app_ram_t){0};
}

/* The layer must stay whole. Try to keep the smaller regions together too. With more
 * fragmentation, ask for the biggest remaining region first so small ones cannot displace it. */
static bool split(app_ram_t *ram, uint32_t data)
{
    if (!ram->layer)
        ram->layer = ram->blocks[0] = heap_caps_aligned_alloc(16, LAYER, CAPS);
    if (!ram->layer)
        return false;
    ram->stack = ram->blocks[1] = heap_caps_aligned_alloc(16, APP_STACK + VALUES_ROOM + data, CAPS);
    if (ram->stack) {
        ram->values = ram->stack + APP_STACK;
        ram->memory = ram->values + VALUES_ROOM;
        return true;
    }

    uint32_t sizes[] = {APP_STACK, VALUES_ROOM, data};
    uint8_t **parts[] = {&ram->stack, &ram->values, &ram->memory};
    int pos = data >= APP_STACK ? 0 : data >= VALUES_ROOM ? 1 : 2;
    for (int i = 0; i < (data ? 3 : 2); i++) {
        int part = i == pos ? 2 : i < pos ? i : i - 1;
        ram->blocks[i + 1] = heap_caps_aligned_alloc(16, sizes[part], CAPS);
        if (!ram->blocks[i + 1])
            return false;
        *parts[part] = ram->blocks[i + 1];
    }
    if (!data)
        ram->memory = ram->values + VALUES_ROOM;
    return true;
}

void *app_ram_detach(app_ram_t *ram)
{
    void *layer = ram->blocks[0];
    if (!ram->blocks[1]) {
        /* The layer is the prefix of a single allocation. TLSF shrinks in place,
         * but the heap API does not guarantee that the result stays aligned. */
        void *smaller = heap_caps_realloc(layer, LAYER, CAPS);
        if (!smaller || (uintptr_t)smaller % 16) {
            if (smaller)
                ram->blocks[0] = smaller;
            app_ram_free(ram);
            return NULL;
        }
        layer = smaller;
    }
    ram->blocks[0] = NULL;
    app_ram_free(ram);
    return layer;
}

static bool take_parts(app_ram_t *ram, uint32_t size)
{
    if (!split(ram, size - FIXED)) {
        app_ram_free(ram);
        return false;
    }
    memset(ram->layer, 0, LAYER);
    memset(ram->stack, 0, APP_STACK);
    memset(ram->values, 0, VALUES_ROOM);
    if (size > FIXED)
        memset(ram->memory, 0, size - FIXED);
    return true;
}

bool app_ram_take(app_ram_t *ram, uint32_t memory)
{
    uint32_t size = app_ram_need(memory);
    *ram = (app_ram_t){0};
    if (!size)
        return false;
    ram->layer = ram->blocks[0] = far_end(size);
    if (!ram->layer)
        return take_parts(ram, size);
    ram->stack = ram->layer + LAYER;
    ram->values = ram->stack + APP_STACK;
    ram->memory = ram->values + VALUES_ROOM;
    memset(ram->layer, 0, size);
    return true;
}

bool app_ram_reuse(app_ram_t *ram, uint32_t memory, void *layer)
{
    if (layer) {
        uint32_t size = app_ram_need(memory);
        *ram = (app_ram_t){.layer = layer, .blocks = {layer}};
        if (!size) {
            app_ram_free(ram);
            return false;
        }
        if (take_parts(ram, size))
            return true;
        /* Releasing the layer may have joined two holes. Try again normally. */
    }
    return app_ram_take(ram, memory);
}
