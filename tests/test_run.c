/* Exercise the real loader, callbacks and buffered saves. Only the task scheduler,
 * the flash mapping, peripheral services and NVS are replaced here. */
#include <setjmp.h>
#include <string.h>

#include "app_ram.h"
#include "esp_heap_caps.h"
#include "system/run.h"
#include "test.h"

#define SUMIOS_HOST_TEST 1
#define RTC_NOINIT_ATTR
typedef unsigned StaticTask_t;
typedef StaticTask_t *TaskHandle_t;
typedef uint8_t StackType_t;
static TaskHandle_t task, current;
static bool refuse_task, mapped, stalled;
static void (*dispatch)(void *);
static jmp_buf idle;
static unsigned starts, ends, cleanup[4];
static int64_t tick;

static TaskHandle_t xTaskCreateStaticPinnedToCore(void (*entry)(void *), const char *name,
        int depth, void *arg, int priority, StackType_t *stack, StaticTask_t *tcb, int core)
{
    CHECK(!task && !mapped && !strcmp(name, "app") && !arg);
    CHECK(depth == APP_STACK && priority > 0 && core == 1);
    CHECK(stack && !((uintptr_t)stack % 16));
    memset(stack, 0x55, depth);
    if (refuse_task)
        return NULL;
    dispatch = entry;
    task = tcb;
    return task;
}

static void vTaskDelete(TaskHandle_t which)
{
    CHECK(task && which == task && mapped);
    task = NULL;
}

static void xTaskNotifyGive(TaskHandle_t which)
{
    CHECK(task && which == task && !current && !run_done());
    if (stalled)
        return;
    current = task;
    if (!setjmp(idle))
        dispatch(NULL);
    current = NULL;
    CHECK(run_done());
}

#define xTaskGetCurrentTaskHandle() current
#define ulTaskNotifyTake(clear, delay) ((void)0)
#define esp_timer_get_time() tick
#define esp_task_wdt_reset() ((void)0)
static void release_nested_call(void);
static unsigned suspended;
#define vTaskDelay(delay) release_nested_call()
#define vTaskSuspend(task) (++suspended)

typedef int nvs_handle_t;
typedef struct { size_t available_entries; } nvs_stats_t;
enum { ESP_OK = 0, NVS_READONLY, NVS_READWRITE };
static bool nvs_busy;
static unsigned commits;
static size_t available = 1000;

static int nvs_open_from_partition(const char *partition, const char *name, int mode, int *out)
{
    CHECK(!strcmp(partition, "settings") && !strncmp(name, "app-", 4));
    *out = 1;
    return nvs_busy || mode == NVS_READONLY;
}

static int nvs_set_blob(int handle, const char *key, const void *value, size_t size)
{
    CHECK(mapped && handle == 1 && key[0] && size && size <= 1024);
    CHECK(((const uint8_t *)value)[size - 1] == 0x26);
    return ESP_OK;
}

static inline int nvs_commit(nvs_handle_t handle)
{
    CHECK_EQ(handle, 1);
    commits++;
    return ESP_OK;
}

#define nvs_get_stats(partition, stats) ((stats)->available_entries = available, ESP_OK)
#define nvs_set_u32(handle, key, value) ((void)(value), 1)
#define nvs_get_u32(handle, key, out) ((void)(key), 1)
#define nvs_get_blob(handle, key, data, size) 1
#define nvs_erase_key(handle, key) ((void)0)
#define nvs_close(handle) ((void)0)

#include "../components/system/src/run.c"
#include "../components/system/src/values.c"

/* Resume one nested service call for each tick the screen task waits. */
static void release_nested_call(void)
{
    CHECK(stalled && mapped && task && run.stopping && run.held);
    current = task;
    app_release();
    current = NULL;
    CHECK_EQ(suspended, run.held == 0);
}

/* Each block has ASan red zones. Limit the total and the largest single
 * allocation separately so fragmented and exhausted heaps can be repeated. */
enum { RGB = GFX_W * GFX_ROWS * 2, MAX = RGB + APP_STACK + VALUES_ROOM + OS_MEMORY_MAX };
static size_t budget = MAX, largest = MAX, held;
static bool fail_shrink;
static struct { void *p; size_t bytes; } blocks[4];

size_t heap_caps_get_largest_free_block(uint32_t caps)
{
    CHECK_EQ(caps, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    return budget - held < largest ? budget - held : largest;
}

void *heap_caps_malloc(size_t size, uint32_t caps)
{
    if (size > heap_caps_get_largest_free_block(caps))
        return NULL;
    for (int i = 0; i < 4; i++) {
        if (blocks[i].p)
            continue;
        blocks[i].p = malloc(size);
        CHECK(blocks[i].p);
        memset(blocks[i].p, 0xaf, size);
        blocks[i].bytes = size;
        held += size;
        return blocks[i].p;
    }
    abort();
}

void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps)
{
    CHECK_EQ(alignment, 16);
    CHECK_EQ(size % alignment, 0);
    return heap_caps_malloc(size, caps);
}

void *heap_caps_realloc(void *ptr, size_t size, uint32_t caps)
{
    CHECK_EQ(caps, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (fail_shrink)
        return NULL;
    for (int i = 0; i < 4; i++) {
        if (blocks[i].p != ptr)
            continue;
        CHECK(size < blocks[i].bytes);
        held -= blocks[i].bytes - size;
        blocks[i].bytes = size;
        blocks[i].p = realloc(ptr, size);
        CHECK(blocks[i].p);
        return blocks[i].p;
    }
    abort();
}

void heap_caps_free(void *ptr)
{
    for (int i = 0; i < 4; i++) {
        if (blocks[i].p != ptr)
            continue;
        held -= blocks[i].bytes;
        free(ptr);
        blocks[i].p = NULL;
        return;
    }
    abort();
}

static struct package_image {
    os_package_t header;
    os_app_t app;
} image;
static const catalog_t catalog = {.flash = (const uint8_t *)&image, .count = 1};
const catalog_t *apps_catalog(void) { return &catalog; }
void apps_map(int i) { CHECK(!i && task && !mapped); mapped = true; starts++; }
void apps_unmap(void) { CHECK(mapped && !task); mapped = false; ends++; }
void keyboard_wake(void) { longjmp(idle, 1); }
void slots_restart(void) { abort(); }
void chat_end_app(void) { CHECK(!task && mapped); cleanup[0]++; }
void files_end(void) { CHECK(!task && !mapped); cleanup[1]++; }
void tone_end(void) { CHECK(!task && !mapped); cleanup[2]++; }
void tilt_end(void) { CHECK(!task && !mapped); cleanup[3]++; }
int64_t screen_dark_us(int64_t now) { CHECK_EQ(now, tick); return 0; }
uint32_t table_count(void) { return 100; }

static void open_cb(void *data, int64_t now)
{
    CHECK_EQ(now, tick);
    CHECK(mapped && !run_typing() && !values_waiting());
    for (size_t i = 0; i < image.app.memory; i++)
        if (((uint8_t *)data)[i]) {
            CHECK(0);
            break;
        }
    memset(data, 0xcd, image.app.memory);
    os_typing(true);
}

static bool key_cb(void *data, const os_key_t *key, int64_t now)
{
    CHECK(now == tick && data == run.ram.memory);
    return key->code != OS_KEY_ESC;
}

static int64_t draw_cb(void *data, gfx_surface_t *s, int64_t now)
{
    CHECK(data == run.ram.memory && s == run_layer());
    CHECK_EQ(s->format, run.ram.compact ? GFX_WHITE4 : GFX_RGB565);
    CHECK_EQ(s->dirty_x0, GFX_W);
    CHECK_EQ(s->dirty_x1, 0);
    size_t size = (size_t)s->stride * s->h;
    CHECK_EQ(size, run.ram.compact ? RGB / 4 : RGB);
    CHECK(!memcmp(s->pixels, (const uint8_t[RGB]){0}, size));
    memset(s->pixels, 0xd7, size);
    return now - 1;
}

static void close_cb(void *data)
{
    CHECK(data == run.ram.memory);
    CHECK(os_save("place", "\x26", 1));
}

static void prepare(uint32_t bytes, bool compact)
{
    image.header = (os_package_t){.header = sizeof(os_package_t), .api = SUMIOS_API,
        .app = OS_APP_DATA + offsetof(struct package_image, app), .id = "reader", .version = "1.1.0"};
    if (compact)
        strcpy(image.header.id, "vpn");
    image.app = (os_app_t){SUMIOS_API, bytes, open_cb, close_cb, key_cb, draw_cb};
}

static void enter(void **layer)
{
    CHECK_EQ(run_start_with_layer(0, layer), RUN_OPENED);
    CHECK(!*layer && task && mapped && run_done());
    CHECK_EQ(held, run_need(&image.header));
    /* On the S3 this address maps the package. Use its host view for callbacks. */
    run.app = &image.app;
    run_open(++tick);
    CHECK(run_typing());
    run_key(&(os_key_t){.code = OS_KEY_ENTER}, tick);
    CHECK(run_used());
    run_key(&(os_key_t){.code = OS_KEY_ESC}, tick);
    CHECK(!run_used());
    run_draw(tick);
    CHECK_EQ(run_next(), tick);
}

static void idle_check(void *layer)
{
    char id[16];
    CHECK(!task && !mapped && !run_crashed(id));
    CHECK_EQ(held, layer ? RGB : 0);
    CHECK_EQ(starts, ends);
    for (int j = 0; j < 4; j++)
        CHECK_EQ(cleanup[j], ends);
}

static void switching(void)
{
    void *layer = NULL;
    const unsigned sizes[] = {0, 1, OS_MEMORY_MAX, 4097, 5448};
    for (int i = 0; i < 500; i++) {
        const bool compact = i % 5 == 4;
        prepare(sizes[i % 5], compact);
        largest = i % 2 ? RGB : MAX;
        budget = run_need(&image.header);
        /* A normal layer left from the previous app may temporarily exceed a
         * compact app's budget. It is returned before the next allocation. */
        enter(&layer);
        unsigned before = commits;
        if (i % 7)
            run_close();
        run_end_to(&layer);
        CHECK_EQ(commits, before + (i % 7 != 0));
        CHECK_EQ(layer != NULL, !compact);
        idle_check(layer);
    }
}

static void refused(void)
{
    for (int i = 0; i < 7; i++) {
        void *layer = NULL;
        budget = largest = MAX;
        prepare(123, false);
        enter(&layer);
        fail_shrink = i == 6;
        run_end_to(&layer);
        fail_shrink = false;
        idle_check(layer);
        CHECK_EQ(layer == NULL, i == 6);
        prepare(OS_MEMORY_MAX, false);
        run_start_t reason = RUN_NO_MEMORY;
        switch (i) {
        case 0: image.header.api++; reason = RUN_TOO_NEW; break;
        case 1: image.header.needs = table_count() + 1; reason = RUN_TOO_NEW; break;
        case 2: image.app.api--; reason = RUN_TOO_OLD; break;
        case 3: image.app.memory = UINT32_MAX; break;
        case 4: budget = MAX - 1; break;
        case 5: refuse_task = true; break;
        case 6: largest = RGB - 1; break;
        }
        CHECK_EQ(run_start_with_layer(0, &layer), reason);
        CHECK_EQ(layer != NULL, i < 3);
        idle_check(layer);
        if (layer)
            heap_caps_free(layer);
        idle_check(NULL);
        refuse_task = false;
        budget = largest = MAX;
        prepare(OS_MEMORY_MAX, false);
        CHECK_EQ(run_start(0), RUN_OPENED);
        run_end();
        idle_check(NULL);
    }
}

static void stuck_app(void)
{
    void *layer = NULL;
    prepare(OS_MEMORY_MAX, false);
    enter(&layer);
    stalled = true;
    run_draw(tick);
    CHECK(!run_done());
    current = task;
    app_hold();
    app_hold();
    current = NULL;
    run_end_to(&layer);
    CHECK_EQ(suspended, 1);
    idle_check(layer);
    stalled = false;
    prepare(0, false);
    enter(&layer);
    run_close();
    run_end();
    idle_check(NULL);
}

static void failed_save(void)
{
    void *layer = NULL;
    prepare(128, false);
    enter(&layer);
    uint8_t data[1024], old = 0;
    memset(data, 0x26, sizeof data);
    available = 0;
    CHECK(!os_save("first", data, 1));
    CHECK(!values_waiting());
    available = 1000;
    CHECK(os_save("first", data, 1));
    CHECK(os_save("second", data, sizeof data));
    nvs_busy = true; /* Growing the first record requires a flush that cannot proceed. */
    CHECK(!os_save("first", data, sizeof data));
    CHECK_EQ(os_load("first", &old, 1), 1);
    CHECK_EQ(old, data[0]);
    CHECK_EQ(os_load("second", &old, 1), sizeof data);
    nvs_busy = false;
    unsigned before = commits;
    CHECK(os_save("first", data, sizeof data));
    CHECK_EQ(commits, before + 1);
    CHECK_EQ(os_load("first", &old, 1), sizeof data);
    run_end();
    CHECK_EQ(commits, before + 2);
    idle_check(NULL);
}

int main(void)
{
    switching();
    refused();
    stuck_app();
    failed_save();
    TEST_END();
}
