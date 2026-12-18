#include "system/run.h"

#include <string.h>

#include "board/keyboard.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "system/apps.h"
#include "system/services.h"
#include "system/slots.h"
#include "values.h"

/* One block holds everything an app has, so that giving it back leaves the heap as it was:
 * its layer, its stack, the values it saves and its memory. */
enum {
    LAYER = GFX_W * GFX_ROWS * 2,
    STACK = 12 * 1024,
    FIXED = LAYER + STACK + VALUES_ROOM,
    PRIORITY = 4, /* Below the screen task. */
    CORE = 1,
    API_MIN = RUN_API_MIN,
    API_MAX = SUMIOS_API,
    LEAVE_MS = 5000, /* For a stuck app to come out of a call into the system. */
};
#define MARK 0x0A99F00Du

static struct {
    const os_app_t *app;
    uint8_t *block;
    void *memory;
    gfx_surface_t layer;
    gfx_app_layer_t scene;
    TaskHandle_t task;
    run_call_t call;
    os_key_t key;
    int64_t now, next;
    bool used, done;
    volatile bool typing, stopping;
    volatile uint32_t held;
} run = {.done = true};
static StaticTask_t tcb;

/* The app that is open. It survives a restart, and the check tells a restart from a power loss. */
static RTC_NOINIT_ATTR struct {
    char id[16];
    uint32_t check;
} open_app;

static uint32_t check(void)
{
    return catalog_crc(MARK, open_app.id, sizeof open_app.id);
}

static void runner(void *unused)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const os_app_t *a = run.app;
        switch (run.call) {
        case RUN_OPEN:
            a->open(run.memory, run.now);
            break;
        case RUN_KEY:
            run.used = a->key(run.memory, &run.key, run.now);
            break;
        case RUN_DRAW: {
            int64_t next = a->draw(run.memory, &run.layer, run.now);
            run.next = next > run.now ? next : run.now;
            break;
        }
        case RUN_CLOSE:
            a->close(run.memory);
            break;
        }
        __atomic_store_n(&run.done, true, __ATOMIC_RELEASE);
        keyboard_wake();
    }
}

static const os_app_t *table_of(const os_package_t *p)
{
    return (const os_app_t *)(const void *)((const uint8_t *)p + (p->app - OS_APP_DATA));
}

uint32_t run_need(const os_package_t *p)
{
    return FIXED + ((table_of(p)->memory + 15) & ~15u);
}

/* The far end of the largest free piece of memory. The system allocates a few bytes that it keeps
 * while an app is open, for saved values above all. At the near end they would lie behind the app's
 * block and cut the free memory in two once it is closed, until no large app fits any more. */
static void *far_end(uint32_t size)
{
    enum { CAPS = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT };
    /* The heap looks only among pieces of at least the size with its header and alignment, rounded
     * up to a multiple of a sixteenth of the power of two below: a heap of 256 KB or less keeps 16
     * lists between two powers of two. So up to a sixteenth of the size stays free after it. */
    uint32_t largest = heap_caps_get_largest_free_block(CAPS), room = size + size / 16 + 64;
    void *near = largest > room ? heap_caps_malloc(largest, CAPS) : NULL;
    if (near)
        near = heap_caps_realloc(near, largest - room, CAPS);
    void *block = heap_caps_aligned_alloc(16, size, CAPS);
    heap_caps_free(near);
    return block;
}

run_start_t run_start(int i)
{
    const os_package_t *p = catalog_app(apps_catalog(), i);
    if (p->api > API_MAX || p->needs > table_count())
        return RUN_TOO_NEW;
    if (p->api < API_MIN || table_of(p)->api != p->api)
        return RUN_TOO_OLD;
    uint32_t size = run_need(p);
    if (table_of(p)->memory > OS_MEMORY_MAX)
        return RUN_NO_MEMORY;
    run.block = far_end(size);
    if (!run.block)
        return RUN_NO_MEMORY;
    memset(run.block, 0, size);
    apps_map(i);

    run.app = (const os_app_t *)p->app;
    run.memory = run.block + FIXED;
    gfx_surface_init(&run.layer, run.block, GFX_W, GFX_ROWS, GFX_RGB565);
    run.scene = (gfx_app_layer_t){.rgb565 = (const uint16_t *)(void *)run.block};
    values_start(run.block + LAYER + STACK, p->id);
    run.typing = run.stopping = false;
    run.held = 0;
    run.done = true;
    memcpy(open_app.id, p->id, sizeof open_app.id);
    open_app.check = check();
    run.task =
        xTaskCreateStaticPinnedToCore(runner, "app", STACK, NULL, PRIORITY,
                                      (StackType_t *)(void *)(run.block + LAYER), &tcb, CORE);
    return RUN_OPENED;
}

static void call(run_call_t c, int64_t now)
{
    run.call = c;
    run.now = now;
    run.done = false;
    xTaskNotifyGive(run.task);
}

void run_open(int64_t now)
{
    call(RUN_OPEN, now);
}

void run_key(const os_key_t *key, int64_t now)
{
    run.key = *key;
    call(RUN_KEY, now);
}

void run_draw(int64_t now)
{
    gfx_surface_clip(&run.layer, NULL);
    gfx_surface_clean(&run.layer);
    call(RUN_DRAW, now);
}

void run_close(void)
{
    call(RUN_CLOSE, 0);
}

bool run_done(void)
{
    return __atomic_load_n(&run.done, __ATOMIC_ACQUIRE);
}

bool run_used(void)
{
    return run.used;
}

int64_t run_next(void)
{
    return run.next;
}

bool run_typing(void)
{
    return run.typing;
}

gfx_surface_t *run_layer(void)
{
    return &run.layer;
}

const gfx_app_layer_t *run_scene_layer(void)
{
    return &run.scene;
}

/* Both tasks are on core 1 and the screen task is above the app's, so the app stands still while
 * this looks at it, and is not halfway through anything but a call into the system. It stops by
 * itself at the end of that call. */
static void take_task(void)
{
    run.stopping = true;
    for (int ms = 0; run.held; ms++) {
        if (ms == LEAVE_MS)
            slots_restart(); /* A new system on trial is kept first, as the app is at fault. */
        esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    vTaskDelete(run.task);
}

void run_end(void)
{
    take_task();
    values_flush();
    apps_unmap();
    heap_caps_free(run.block);
    run.block = NULL;
    files_end();
    tone_end();
    tilt_end();
    open_app.check = 0;
}

bool run_crashed(char id[16])
{
    if (open_app.check != check())
        return false;
    memcpy(id, open_app.id, sizeof open_app.id);
    open_app.check = 0;
    return true;
}

/* Only the app's own calls count. The system calls the same functions from its tasks too, such as
 * the update task looking at the card, and none of those may stop here once an app has closed. */
void app_hold(void)
{
    if (xTaskGetCurrentTaskHandle() == run.task)
        run.held++;
}

void app_release(void)
{
    if (xTaskGetCurrentTaskHandle() == run.task && !--run.held && run.stopping)
        vTaskSuspend(NULL); /* Until take_task deletes it. */
}

void os_typing(bool on)
{
    run.typing = on;
}
