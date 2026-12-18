/* The device's part of the store: the network, SHA-256 through PSA and the task that does the work.
 * listing.c reads the index and writes a package, tested on a computer. */
#include "system/store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board/keyboard.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "psa/crypto.h"
#include "radio/radio.h"
#include "sumios/app.h"
#include "system/apps.h"
#include "system/listing.h"
#include "system/settings.h"
#include "system/update.h"

#define SOURCE   "https://raw.githubusercontent.com/" UPDATE_REPOSITORY "/HEAD/"
#define INDEX    SOURCE "sumios.json"
#define URL_SIZE (sizeof SOURCE + LINK_APP_FILE_MAX)

/* A download needs 6 KB of stack. The list and what a job needs are taken from the heap. */
enum { STACK = 8192, PRIORITY = 3, CORE = 0, ONLINE_MS = 20000, INDEX_MAX = 256 * 1024 };
enum { JOB_LOOK, JOB_INSTALL };

static const char TAG[] = "store";

/* What a job takes from the heap while it runs. */
typedef union {
    listing_reader_t reader;
    struct {
        listing_install_t in;
        psa_hash_operation_t hash;
        char url[URL_SIZE];
    } install;
} work_t;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static link_store_t facts; /* Under the lock, with `version`. */
static uint32_t version, copied;
static volatile bool busy, stop, installing;

/* Only the screen task changes these while no job runs. A job writes the list before it is
 * published and reads it after. */
static link_app_t *list;
static int kept = -1;
static char removing[sizeof list->id];
static bool closing, again;

static void publish(void)
{
    version++;
    taskEXIT_CRITICAL(&lock);
    keyboard_wake();
}

static void set(link_store_state_t state, link_store_why_t why)
{
    taskENTER_CRITICAL(&lock);
    facts.state = (uint8_t)state;
    facts.why = (uint8_t)why;
    publish();
}

/* Holds Wi-Fi and waits until it is online, unless it is off in Settings. The caller releases
 * it. */
static bool online(void)
{
    wifi_hold();
    if (!settings_current()->wifi)
        return false;
    wifi_facts_t *f = malloc(sizeof *f);
    bool on = false;
    for (int ms = 0; f && !stop && ms < ONLINE_MS; ms += 100) {
        f->version = 0;
        wifi_facts(f);
        on = f->state == RADIO_ONLINE;
        if (on || (f->state == RADIO_FAILED && ms > 1000))
            break;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    free(f);
    return on;
}

/* A system update and the store do not download at once. */
static void wait_for_update(void)
{
    while (update_busy() && !stop)
        vTaskDelay(pdMS_TO_TICKS(100));
}

static bool feed(void *reader, const uint8_t *bytes, size_t size)
{
    return !stop && listing_feed(reader, bytes, size);
}

/* The facts of what is installed come from the view of the partition, which apps_map moves. */
static void compare(int count)
{
    apps_lock();
    listing_compare(list, count, apps_catalog(), SUMIOS_API);
    apps_unlock();
}

static void look(work_t *w)
{
    wait_for_update();
    /* Nothing shows the list meanwhile. It is as long as the last index. */
    link_app_t *longer = heap_caps_realloc(list, LINK_APPS_MAX * sizeof *list, MALLOC_CAP_INTERNAL);
    list = longer ? longer : list;
    if (!online() || !longer) {
        wifi_release();
        set(stop ? LINK_STORE_CLOSED : LINK_STORE_OFFLINE, 0);
        return;
    }
    set(LINK_STORE_CHECKING, 0);
    listing_reader_t *r = &w->reader;
    listing_start(r, list, LINK_APPS_MAX, settings_current()->language, SUMIOS_API);
    download_result_t d = download(INDEX, INDEX_MAX, 20, feed, r);
    wifi_release();
    int count = d == DOWNLOAD_DONE ? listing_end(r) : -1;
    ESP_LOGI(TAG, "index: %d, %d apps", d, count);
    if (count < 0 || stop) {
        set(stop ? LINK_STORE_CLOSED : LINK_STORE_UNREACHABLE, 0);
        return;
    }
    link_app_t *shorter =
        heap_caps_realloc(list, (count ? count : 1) * sizeof *list, MALLOC_CAP_INTERNAL);
    list = shorter ? shorter : list;
    compare(count);
    taskENTER_CRITICAL(&lock);
    facts.apps = list;
    facts.count = (uint8_t)count;
    facts.state = LINK_STORE_READY;
    publish();
}

static void hash(void *context, const void *bytes, size_t size)
{
    psa_hash_update(context, bytes, size);
}

static bool piece(void *install, const uint8_t *bytes, size_t size)
{
    listing_install_t *in = install;
    if (stop)
        return false;
    apps_lock();
    bool ok = listing_install_piece(in, bytes, size);
    apps_unlock();
    uint32_t done = in->writer.done;
    taskENTER_CRITICAL(&lock);
    bool shown = done / 1024 == facts.done / 1024 && done != in->writer.size;
    facts.done = done;
    if (shown)
        taskEXIT_CRITICAL(&lock);
    else
        publish();
    return ok;
}

static link_store_why_t download_app(work_t *w, const link_app_t *app)
{
    listing_install_t *in = &w->install.in;
    uint32_t need, most;
    apps_lock();
    bool room = listing_install_start(in, apps_writable(), app, &need, &most);
    apps_unlock();
    if (!room) {
        taskENTER_CRITICAL(&lock);
        facts.need_kb = need * (OS_APP_PAGE / 1024);
        facts.most_kb = most * (OS_APP_PAGE / 1024);
        taskEXIT_CRITICAL(&lock);
        return LINK_STORE_NO_ROOM;
    }
    psa_hash_operation_t *h = &w->install.hash;
    *h = psa_hash_operation_init();
    psa_hash_setup(h, PSA_ALG_SHA_256);
    in->hash = hash;
    in->context = h;
    if (strncmp(app->file, "https://", 8))
        snprintf(w->install.url, URL_SIZE, SOURCE "%s", app->file);
    else
        snprintf(w->install.url, URL_SIZE, "%s", app->file);
    wait_for_update();
    download_result_t d = DOWNLOAD_FAILED;
    if (online())
        d = download(w->install.url, app->size, 5 * 60, piece, in);
    wifi_release();
    ESP_LOGI(TAG, "%s: %d after %lu bytes", w->install.url, d, (unsigned long)in->writer.done);
    uint8_t digest[32];
    size_t n;
    if (psa_hash_finish(h, digest, sizeof digest, &n) != PSA_SUCCESS)
        memset(digest, 0, sizeof digest);
    if (stop)
        return LINK_STORE_STOPPED;
    if (d == DOWNLOAD_STOPPED || d == DOWNLOAD_TOO_LARGE || d == DOWNLOAD_NOT_FOUND)
        return LINK_STORE_DAMAGED;
    if (d != DOWNLOAD_DONE || in->writer.done != in->writer.size)
        return LINK_STORE_CUT;
    set(LINK_STORE_WRITING, 0);
    apps_lock();
    const char *why = listing_install_end(in, app, digest);
    apps_unlock();
    if (why) {
        ESP_LOGW(TAG, "%s: %s", app->id, why);
        return LINK_STORE_DAMAGED;
    }
    kept = (int)in->page;
    return 0;
}

static void work(void *job)
{
    work_t *w = heap_caps_malloc(sizeof *w, MALLOC_CAP_INTERNAL);
    int which = (int)(intptr_t)job;
    if (which == JOB_LOOK) {
        if (w)
            look(w);
        else
            set(LINK_STORE_UNREACHABLE, 0);
    } else {
        link_store_why_t why = w ? download_app(w, &list[facts.app]) : LINK_STORE_CUT;
        /* A package that is whole becomes the app in store_settle. */
        if (kept < 0 && !closing)
            set(LINK_STORE_FAILED, why);
    }
    if (w && which == JOB_INSTALL)
        psa_hash_abort(&w->install.hash);
    heap_caps_free(w);
    ESP_LOGI(TAG, "%u bytes of stack never used", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    /* After a close, the list goes with the job. A close after this finds the job gone. */
    taskENTER_CRITICAL(&lock);
    link_app_t *dropped = closing ? list : NULL;
    list = closing ? NULL : list;
    closing = false;
    busy = installing = false;
    publish();
    heap_caps_free(dropped);
    vTaskDelete(NULL);
}

/* Starts `job` unless one runs. */
static bool begin(int job)
{
    taskENTER_CRITICAL(&lock);
    bool idle = !busy;
    busy = true;
    installing |= idle && job == JOB_INSTALL;
    taskEXIT_CRITICAL(&lock);
    if (!idle)
        return false;
    stop = false;
    if (xTaskCreatePinnedToCore(work, "store", STACK, (void *)(intptr_t)job, PRIORITY, NULL,
                                CORE) == pdPASS)
        return true;
    taskENTER_CRITICAL(&lock);
    busy = installing = false;
    taskEXIT_CRITICAL(&lock);
    return false;
}

bool store_facts(link_store_t *out)
{
    taskENTER_CRITICAL(&lock);
    bool fresh = copied != version;
    if (fresh)
        *out = facts;
    copied = version;
    taskEXIT_CRITICAL(&lock);
    return fresh;
}

void store_look(void)
{
    taskENTER_CRITICAL(&lock);
    closing = false;
    facts = (link_store_t){.state = LINK_STORE_CONNECTING};
    publish();
    if (busy) {
        again = true;
        stop = true;
    } else if (!begin(JOB_LOOK)) {
        set(LINK_STORE_UNREACHABLE, 0);
    }
}

void store_install(int app)
{
    if (!list || app < 0 || app >= facts.count) {
        set(LINK_STORE_FAILED, LINK_STORE_STOPPED);
        return;
    }
    taskENTER_CRITICAL(&lock);
    facts.app = (uint8_t)app;
    facts.done = 0;
    facts.why = 0;
    facts.state = LINK_STORE_DOWNLOADING;
    publish();
    if (!begin(JOB_INSTALL))
        set(LINK_STORE_FAILED, LINK_STORE_STOPPED);
}

void store_stop(void)
{
    stop = true;
}

void store_remove(int app)
{
    if (list && app >= 0 && app < facts.count)
        memcpy(removing, list[app].id, sizeof removing);
}

/* The shell has let go of the list already. A job that runs lets it go as it ends. */
void store_close(void)
{
    stop = true;
    again = false;
    taskENTER_CRITICAL(&lock);
    bool idle = !busy;
    closing = !idle;
    facts = (link_store_t){.state = LINK_STORE_CLOSED};
    publish();
    if (idle) {
        heap_caps_free(list);
        list = NULL;
    }
}

bool store_settle(void)
{
    if (busy)
        return false;
    catalog_t *c = apps_writable();
    bool changed = kept >= 0 || removing[0];
    if (kept >= 0) {
        int i = catalog_keep(c, (uint32_t)kept);
        kept = -1;
        ESP_LOGI(TAG, "kept as app %d of %d", i, c->count);
        /* Unless the store closed meanwhile. */
        if (list)
            set(i >= 0 ? LINK_STORE_DONE : LINK_STORE_FAILED, i >= 0 ? 0 : LINK_STORE_DAMAGED);
    }
    if (removing[0]) {
        int i = catalog_find(c, removing);
        if (i >= 0)
            catalog_forget(c, i);
        removing[0] = 0;
    }
    if (changed && list) {
        listing_compare(list, facts.count, c, SUMIOS_API);
        taskENTER_CRITICAL(&lock);
        publish();
    }
    if (again) {
        again = false;
        store_look();
    }
    return changed;
}

bool store_busy(void)
{
    return busy;
}

bool store_writing(void)
{
    taskENTER_CRITICAL(&lock);
    bool writing = installing || kept >= 0 || removing[0];
    taskEXIT_CRITICAL(&lock);
    return writing;
}
