/* A first-fit heap with persistent allocations between the holes. Releasing a block restores
 * the hole, including any space left at either end. */
#include <string.h>

#include "app_ram.h"
#include "esp_heap_caps.h"
#include "sumios/app.h"
#include "test.h"
#include "values.h"

enum { CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, LAYER = 65280 };
static _Alignas(16) uint8_t arena[192 * 1024];
static struct {
    uint8_t *base;
    size_t size;
} live[12];
static int count, calls, fail_at;
static bool rounded;

static size_t gap(int i, uint8_t **start)
{
    *start = i ? live[i - 1].base + live[i - 1].size : arena;
    return (i == count ? arena + sizeof arena : live[i].base) - *start;
}

size_t heap_caps_get_largest_free_block(uint32_t caps)
{
    CHECK_EQ(caps, CAPS);
    size_t largest = 0;
    for (int i = 0; i <= count; i++) {
        uint8_t *p;
        size_t size = gap(i, &p);
        if (size > largest)
            largest = size;
    }
    return rounded ? largest & ~(size_t)2047 : largest;
}

void *heap_caps_malloc(size_t size, uint32_t caps)
{
    CHECK_EQ(caps, CAPS);
    CHECK(size > 0);
    if (++calls == fail_at)
        return NULL;
    for (int i = 0; i <= count; i++) {
        uint8_t *p;
        size_t available = gap(i, &p);
        if (rounded)
            available &= ~(size_t)2047;
        if (available < size)
            continue;
        memmove(live + i + 1, live + i, (count - i) * sizeof *live);
        live[i].base = p;
        live[i].size = size;
        count++;
        return p;
    }
    return NULL;
}

void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps)
{
    CHECK_EQ(alignment, 16);
    CHECK_EQ(size % alignment, 0);
    return heap_caps_malloc(size, caps);
}

void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps)
{
    CHECK_EQ(caps, CAPS);
    CHECK(ptr == live[0].base && size < live[0].size);
    if (++calls == fail_at)
        return NULL;
    live[0].size = size & ~(size_t)15;
    return ptr;
}

void heap_caps_free(void *ptr)
{
    for (int i = 0; i < count; i++) {
        if (live[i].base != ptr)
            continue;
        count--;
        memmove(live + i, live + i + 1, (count - i) * sizeof *live);
        return;
    }
    CHECK(0); /* Double free or a pointer inside a block. */
}

static void launch(uint32_t data, int fail, int blocks)
{
    int before = count;
    size_t largest = heap_caps_get_largest_free_block(CAPS);
    memset(arena, 0xaa, sizeof arena);
    app_ram_t ram = {0};
    calls = 0;
    fail_at = fail;
    bool ok = app_ram_reuse(&ram, data, false, NULL);
    CHECK_EQ(ok, blocks > 0);
    CHECK_EQ(count, before + blocks);
    if (ok) {
        uint8_t *parts[] = {ram.layer, ram.stack, ram.values, ram.memory};
        size_t sizes[] = {LAYER, APP_STACK, VALUES_ROOM, (data + 15) & ~15u};
        for (int i = 0; i < 4; i++) {
            CHECK(parts[i] && (uintptr_t)parts[i] % 16 == 0);
            /* A previous part would leave a mark if the regions overlapped. */
            for (size_t j = 0; j < sizes[i]; j++)
                if (parts[i][j]) {
                    CHECK(0);
                    break;
                }
            memset(parts[i], i + 1, sizes[i]);
        }
        app_ram_free(&ram);
    }
    CHECK(!ram.layer && !ram.stack && !ram.values && !ram.memory);
    app_ram_free(&ram);
    CHECK_EQ(count, before);
    CHECK_EQ(heap_caps_get_largest_free_block(CAPS), largest);
    for (int i = 0; i < count; i++)
        CHECK_EQ(*live[i].base, 0xaa);
}

static void switching(void)
{
    app_ram_t ram;
    /* A split layer between persistent allocations. ESP-IDF TLSF rounds the
     * reported size down to 63,488 and searches the next class for 65,280. */
    void *first = heap_caps_malloc(65536, CAPS);
    void *pin = heap_caps_malloc(65536 + 4096, CAPS);
    heap_caps_free(first);
    rounded = true;
    CHECK(app_ram_reuse(&ram, 18336, false, NULL));
    rounded = false;
    void *barrier = heap_caps_malloc(256, CAPS);
    rounded = true;
    app_ram_free(&ram);
    CHECK_EQ(heap_caps_get_largest_free_block(CAPS), 63488);
    CHECK(!app_ram_reuse(&ram, 5248, false, NULL));
    heap_caps_free(barrier);
    CHECK(app_ram_reuse(&ram, 18336, false, NULL));
    rounded = false;
    barrier = heap_caps_malloc(256, CAPS);
    rounded = true;
    for (int i = 0; i < 100; i++) {
        memset(ram.layer, 0xaa, LAYER);
        void *layer = app_ram_detach(&ram);
        CHECK_EQ(count, 3);
        CHECK(app_ram_reuse(&ram, i % 2 ? 18336 : 5248, false, layer));
        CHECK(ram.layer == layer && !ram.layer[0] && !ram.layer[LAYER - 1]);
    }
    CHECK(!app_ram_reuse(&ram, UINT32_MAX, false, app_ram_detach(&ram)));
    CHECK_EQ(count, 2);
    rounded = false;
    heap_caps_free(barrier);
    heap_caps_free(pin);

    /* A single block shrinks to just the layer. Failure releases the original. */
    for (int fail = 0; fail < 2; fail++) {
        CHECK(app_ram_reuse(&ram, 18336, false, NULL));
        CHECK_EQ(count, 1);
        fail_at = fail ? calls + 1 : 0;
        void *layer = app_ram_detach(&ram);
        CHECK_EQ(count, !fail);
        if (layer)
            CHECK_EQ(live[0].size, LAYER);
        CHECK(app_ram_reuse(&ram, 80, false, layer));
        app_ram_free(&ram);
        CHECK_EQ(count, 0);
    }
    fail_at = 0;

    /* With a pinned layer, neither side fits the new data. Freeing the layer
     * lets the ordinary allocation join both sides and retry. */
    void *head = heap_caps_malloc(40000, CAPS);
    void *layer = heap_caps_malloc(LAYER, CAPS);
    void *tail = heap_caps_malloc(40000, CAPS);
    pin = heap_caps_malloc(sizeof arena - 80000 - LAYER, CAPS);
    heap_caps_free(head);
    heap_caps_free(tail);
    CHECK(app_ram_reuse(&ram, OS_MEMORY_MAX, false, layer));
    CHECK_EQ(count, 2);
    app_ram_free(&ram);
    heap_caps_free(pin);
    CHECK_EQ(count, 0);
}

static void compact_layer(void)
{
    os_package_t p = {.id = "vpn", .version = "1.0.0", .api = SUMIOS_API};
    CHECK(!app_ram_compact(&p));
    strcpy(p.version, "1.0.1");
#ifdef SUMIOS_VPN
    CHECK(app_ram_compact(&p));
#else
    CHECK(!app_ram_compact(&p));
#endif
    strcpy(p.version, "1.1.0");
#ifdef SUMIOS_VPN
    CHECK(app_ram_compact(&p));
#else
    CHECK(!app_ram_compact(&p));
#endif
    p.api--;
    CHECK(!app_ram_compact(&p));
    p.api++;
    strcpy(p.id, "vpn2");
    CHECK(!app_ram_compact(&p));
    strcpy(p.id, "vpn");
    strcpy(p.version, "1.1.1");
    CHECK(!app_ram_compact(&p));
    strcpy(p.version, "1.0.10");
    CHECK(!app_ram_compact(&p));

    app_ram_t ram;
    CHECK_EQ(app_ram_need(5448, true), app_ram_need(5448, false) - 48960);
    CHECK(!app_ram_need(UINT32_MAX, true));
    CHECK(app_ram_reuse(&ram, 0, false, NULL));
    void *layer = app_ram_detach(&ram);
    CHECK(layer);
    CHECK(app_ram_reuse(&ram, 5448, true, layer));
    CHECK_EQ(count, 1);
    CHECK_EQ(live[0].size, app_ram_need(5448, true));
    CHECK_EQ(ram.stack - ram.layer, 16320);
    CHECK(!app_ram_detach(&ram));
    CHECK_EQ(count, 0);

    /* A split compact layer also stays out of the RGB565 reuse path. */
    void *hole = heap_caps_malloc(16320, CAPS);
    void *pin = heap_caps_malloc(sizeof arena - 16320 - 20000, CAPS);
    heap_caps_free(hole);
    CHECK(app_ram_reuse(&ram, 5448, true, NULL));
    CHECK_EQ(count, 3);
    CHECK_EQ(live[0].size, 16320);
    CHECK(!app_ram_detach(&ram));
    CHECK_EQ(count, 1);
    heap_caps_free(pin);
    CHECK(app_ram_reuse(&ram, 0, false, NULL));
    CHECK_EQ(ram.stack - ram.layer, LAYER);
    app_ram_free(&ram);
    CHECK_EQ(count, 0);
}

int main(void)
{
    compact_layer();
    switching();
    CHECK_EQ(app_ram_need(0, false), 79616);
    CHECK_EQ(app_ram_need(1, false), 79632);
    CHECK_EQ(app_ram_need(OS_MEMORY_MAX, false), 128768);
    launch(OS_MEMORY_MAX + 1, 0, 0);
    launch(UINT32_MAX, 0, 0);
    launch(OS_LARGE(0, 1), 0, 0); /* No block for a large app here. */
    launch(OS_LARGE(100, OS_BLOCK_MAX), 0, 0);
    CHECK_EQ(calls, 0);
    /* Fail the reservation, its shrink and the preferred placement in turn. */
    for (int fail = 0; fail <= 3; fail++)
        launch(OS_MEMORY_MAX, fail, 1);

    /* Two 64 KiB holes separated by persistent system state. */
    void *first = heap_caps_malloc(65536, CAPS);
    void *system_state = heap_caps_malloc(65536, CAPS);
    heap_caps_free(first);
    CHECK(heap_caps_get_largest_free_block(CAPS) < app_ram_need(0, false));
    launch(OS_MEMORY_MAX, 0, 2);
    launch(OS_MEMORY_MAX, 2, 0); /* Layer. */
    launch(OS_MEMORY_MAX, 3, 4); /* Combined remainder fails. */
    heap_caps_free(system_state);

    /* Four holes of exactly the sizes of the individual regions. */
    size_t sizes[] = {LAYER, OS_MEMORY_MAX, APP_STACK, VALUES_ROOM};
    void *holes[4], *pins[4];
    for (int i = 0; i < 4; i++) {
        holes[i] = heap_caps_malloc(sizes[i], CAPS);
        pins[i] = heap_caps_malloc(i == 3 ? sizeof arena - 128768 - 48 : 16, CAPS);
    }
    for (int i = 0; i < 4; i++)
        heap_caps_free(holes[i]);
    for (int fail = 4; fail <= 6; fail++)
        launch(OS_MEMORY_MAX, fail, 0);
    for (int i = 0; i < 150; i++) {
        launch(0, 0, 2);
        launch(17, 0, 2);
        launch(OS_MEMORY_MAX, 0, 4);
    }
    launch(17, 3, 4);
    launch(4097, 3, 4);
    launch(0, 3, 3);
    void *pressure = heap_caps_malloc(16, CAPS);
    launch(0, 0, 0); /* Even the layer no longer fits. */
    heap_caps_free(pressure);
    for (int i = 0; i < 4; i++)
        heap_caps_free(pins[i]);
    CHECK_EQ(count, 0);
    TEST_END();
}
