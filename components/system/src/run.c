#include "system/run.h"

#include <string.h>

#include "app_ram.h"
#include "board/keyboard.h"
#ifndef SUMIOS_HOST_TEST
#include "esp_attr.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#endif
#include "system/apps.h"
#include "system/screen.h"
#include "system/services.h"
#include "system/slots.h"
#include "values.h"

enum {
    PRIORITY = 4, /* Below the screen task. */
    CORE = 1,
    API_MIN = RUN_API_MIN,
    API_MAX = SUMIOS_API,
    LEAVE_MS = 5000, /* For a stuck app to come out of a call into the system. */
};
#define MARK 0x0A99F00Du

static struct {
    const os_app_t *app;
    app_ram_t ram;
    gfx_surface_t layer;
    gfx_app_layer_t scene;
    TaskHandle_t task;
    run_call_t call;
    os_key_t key;
    int64_t now, next;
    bool used, done;
    volatile bool typing, stopping;
    volatile uint32_t held;
    bool game;          /* Its time is counted, from run_start to run_end. */
    int64_t started_at; /* In microseconds of esp_timer. */
    int64_t dark_at;    /* screen_dark_us then: the time the screen is dark is not played. */
    char id[16];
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
    (void)unused;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        const os_app_t *a = run.app;
        switch (run.call) {
        case RUN_OPEN:
            a->open(run.ram.memory, run.now);
            break;
        case RUN_KEY:
            run.used = a->key(run.ram.memory, &run.key, run.now);
            break;
        case RUN_DRAW: {
            int64_t next = a->draw(run.ram.memory, &run.layer, run.now);
            run.next = next > run.now ? next : run.now;
            break;
        }
        case RUN_CLOSE:
            a->close(run.ram.memory);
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
    return app_ram_need(table_of(p)->memory, app_ram_compact(p));
}

run_start_t run_start(int i)
{
    return run_start_with_layer(i, NULL);
}

run_start_t run_start_with_layer(int i, void **layer)
{
    const os_package_t *p = catalog_app(apps_catalog(), i);
    if (p->api > API_MAX || p->needs > table_count())
        return RUN_TOO_NEW;
    if (p->api < API_MIN || table_of(p)->api != p->api)
        return RUN_TOO_OLD;
    void *owned = layer ? *layer : NULL;
    if (layer)
        *layer = NULL;
    if (!app_ram_reuse(&run.ram, table_of(p)->memory, app_ram_compact(p), owned))
        return RUN_NO_MEMORY;
    /* The lower priority task waits for run_open. Nothing else belongs to the app yet. */
    run.task = xTaskCreateStaticPinnedToCore(runner, "app", APP_STACK, NULL, PRIORITY,
                                             (StackType_t *)(void *)run.ram.stack, &tcb, CORE);
    if (!run.task) {
        app_ram_free(&run.ram);
        return RUN_NO_MEMORY;
    }
    apps_map(i);
    run.app = (const os_app_t *)(uintptr_t)p->app;
    gfx_surface_init(&run.layer, run.ram.layer, GFX_W, GFX_ROWS,
                     run.ram.compact ? GFX_WHITE4 : GFX_RGB565);
    run.scene = run.ram.compact
                    ? (gfx_app_layer_t){.indexed = run.ram.layer}
                    : (gfx_app_layer_t){.rgb565 = (const uint16_t *)(void *)run.ram.layer};
    values_start(run.ram.values, p->id);
    run.typing = run.stopping = false;
    run.held = 0;
    run.done = true;
    memcpy(open_app.id, p->id, sizeof open_app.id);
    memcpy(run.id, p->id, sizeof run.id);
    run.game = os_package_group(p) == OS_GROUP_GAMES;
    run.started_at = esp_timer_get_time();
    run.dark_at = screen_dark_us(run.started_at);
    open_app.check = check();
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
    run.task = NULL;
}

/* The time played, in seconds by the id of each game, in the settings partition. */
uint32_t run_played(const char *id)
{
    nvs_handle_t store;
    uint32_t seconds = 0;
    if (nvs_open_from_partition("settings", "played", NVS_READONLY, &store) != ESP_OK)
        return 0;
    if (nvs_get_u32(store, id, &seconds) != ESP_OK)
        seconds = 0;
    nvs_close(store);
    return seconds;
}

/* Once, when the game has closed, so that playing never waits for flash. While the screen was
 * dark nobody played, though the game ran on. */
static void count_played(void)
{
    nvs_handle_t store;
    int64_t now = esp_timer_get_time();
    int64_t played = now - run.started_at - (screen_dark_us(now) - run.dark_at);
    uint32_t seconds = played > 0 ? (uint32_t)((played + 500000) / 1000000) : 0;
    if (!run.game || !seconds ||
        nvs_open_from_partition("settings", "played", NVS_READWRITE, &store) != ESP_OK)
        return;
    uint32_t before = 0;
    if (nvs_get_u32(store, run.id, &before) != ESP_OK)
        before = 0;
    uint32_t total = before + seconds < before ? UINT32_MAX : before + seconds;
    if (nvs_set_u32(store, run.id, total) == ESP_OK)
        nvs_commit(store);
    nvs_close(store);
}

void run_end(void)
{
    run_end_to(NULL);
}

void run_end_to(void **layer)
{
    take_task();
    chat_end_app();
#ifndef SUMIOS_HOST_TEST
    connect_end_app();
    devices_end_app();
    if (!strcmp(run.id, "passwords")) {
        vault_end_app();
        memset(run.ram.stack, 0, APP_STACK);
        memset(run.ram.memory, 0, run.app->memory);
        memset(run.ram.layer, 0, run.layer.stride * GFX_ROWS);
    }
#endif
    values_flush();
    apps_unmap();
    if (layer)
        *layer = app_ram_detach(&run.ram);
    else
        app_ram_free(&run.ram);
    files_end();
    tone_end();
    tilt_end();
    open_app.check = 0;
    count_played();
}

bool run_crashed(char id[16])
{
    if (open_app.check != check())
        return false;
    memcpy(id, open_app.id, sizeof open_app.id);
    open_app.check = 0;
    return true;
}

bool app_is_chat(void)
{
    return xTaskGetCurrentTaskHandle() == run.task && !strcmp(run.id, "chat");
}

const char *app_caller(void)
{
    return xTaskGetCurrentTaskHandle() == run.task ? run.id : NULL;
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

bool app_is_vpn(void)
{
    return xTaskGetCurrentTaskHandle() == run.task && !strcmp(run.id, "vpn");
}
