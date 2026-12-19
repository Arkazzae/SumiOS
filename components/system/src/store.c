/* The device's part of the store: the network, SHA-256 through PSA and the task that does the work.
 * listing.c reads the index and writes a package, tested on a computer. */
#include "system/store.h"
#include "system/store_card.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board/keyboard.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "files.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#ifdef SUMIOS_USB_PORTAL
#include "freertos/semphr.h"
#include "store_upload.h"
#endif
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
enum { STACK = 8192, PRIORITY = 3, CORE = 0, ONLINE_MS = 20000 };
enum { JOB_LOOK, JOB_INSTALL, JOB_REMOVE };

static const char TAG[] = "store";

/* What a job takes from the heap while it runs. */
typedef union {
    listing_reader_t reader;
    struct {
        union {
            listing_install_t in;
            store_card_t card;
        };
        bool damaged, failed;
        psa_hash_operation_t hash;
        char url[URL_SIZE];
    } install;
} work_t;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static link_store_t facts; /* Under the lock, with `version`. */
static uint32_t version, copied, generation;
typedef struct {
    uint32_t page;
#ifdef SUMIOS_USB_PORTAL
    bool usb;
#endif
    char id[16]; /* One offer for the portal, or empty for a whole page. */
} query_t;
static query_t requested;
static volatile bool busy, stop, installing;

/* Only the screen task changes these while no job runs. A job writes the list before it is
 * published and reads it after. */
static link_app_t *list;
/* Card identities live only as long as the offer list, immediately after it. */
static store_card_info_t *cards;
static bool present, indexing;
static int selected, kept = -1;
static struct {
    char id[sizeof list->id];
    uint32_t previous_crc, previous_size, crc;
    bool remove;
} changed_card;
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

/* Read the card before taking the mapping lock. A managed card package stays a card
 * app after it has a copy in flash. A different package with the same id is never
 * permission to update or remove a file. */
static void compare(int count)
{
    cards = (store_card_info_t *)(void *)(list + count);
    memset(cards, 0, count * sizeof *cards);
    present = store_card_list(list, count, cards);
    apps_lock();
    const library_t *l = apps_library();
    const catalog_t *c = apps_catalog();
    listing_compare(list, count, c, SUMIOS_API);
    for (int i = 0; i < count; i++) {
        link_app_t *a = &list[i];
        const store_card_info_t *info = &cards[i];
        int f = catalog_find(c, a->id);
        int k = library_find(l, a->id);
        bool shelf = f < 0 ? k >= 0 : l->twin[f] != 0;
        bool managed = info->state == STORE_CARD_OWNED;
        /* Without the card a shelf entry alone cannot open. Allow a new flash
         * install then, while keeping an existing cached copy tied to its source. */
        a->card = managed || (present ? f < 0 || shelf : f >= 0 && shelf);
        a->card_error = a->card && (!present || info->state == STORE_CARD_ERROR);
        a->card_foreign = info->state == STORE_CARD_FOREIGN ||
                          (present && shelf && info->state == STORE_CARD_MISSING);
        if (managed) {
            if (f >= 0) {
                const os_package_t *p = catalog_app(c, f);
                a->card_foreign = p->crc != info->crc || p->size != info->size;
            } else if (k >= 0) {
                library_cover_file_t file;
                a->card_foreign = !library_cover_file(l, k, &file) ||
                                  !store_card_name(file.name, a->id, file.crc) ||
                                  file.crc != info->crc || file.size != info->size;
            }
            memcpy(a->have, info->version, sizeof a->have);
            a->state = a->api <= SUMIOS_API && catalog_compare(a->version, a->have) > 0
                           ? LINK_APP_UPDATE
                           : LINK_APP_INSTALLED;
        }
        if ((a->card_error || a->card_foreign) && (k >= 0 || managed))
            a->state = LINK_APP_INSTALLED;
    }
    apps_unlock();
}

#ifdef SUMIOS_USB_PORTAL
/* Frozen while a job runs, even if a different Store view is requested. */
static bool usb_selection;

static int local_offer(const char *id)
{
    for (int i = 0; i < store_usb_count(); i++) {
        const store_usb_app_t *a = store_usb_offer(i);
        if (strcmp(a->id, id))
            continue;
        memset(list, 0, sizeof *list);
        strcpy(list->id, a->id);
        strcpy(list->name, !strcmp(settings_current()->language, "pl") ? a->pl : a->name);
        strcpy(list->version, a->version);
        strcpy(list->file, a->file);
        list->api = a->api;
        list->size = a->size;
        memcpy(list->sha256, a->sha256, sizeof list->sha256);
        return 1;
    }
    return 0;
}
#endif

static int offers(work_t *w, const query_t *query, int limit)
{
#ifdef SUMIOS_USB_PORTAL
    if (query->usb) {
        w->reader.total = store_usb_count();
        return local_offer(query->id);
    }
#endif
    if (!online()) {
        wifi_release();
        set(stop ? LINK_STORE_CLOSED : LINK_STORE_OFFLINE, 0);
        return -1;
    }
    set(LINK_STORE_CHECKING, 0);
    listing_reader_t *r = &w->reader;
    const char *language = settings_current()->language;
    if (query->id[0])
        listing_select(r, list, query->id, language, SUMIOS_API);
    else
        listing_page(r, list, limit, query->page * LINK_APPS_MAX, language, SUMIOS_API);
    download_result_t d = download(INDEX, LISTING_BYTES_MAX, 120, feed, r);
    wifi_release();
    int count = d == DOWNLOAD_DONE ? listing_end(r) : -1;
    ESP_LOGI(TAG, "index: %d, %d apps", d, count);
    if (count < 0)
        set(LINK_STORE_UNREACHABLE, 0);
    return count;
}

static void look(work_t *w)
{
    wait_for_update();
    taskENTER_CRITICAL(&lock);
    query_t query = requested;
    taskEXIT_CRITICAL(&lock);
    if (stop)
        return;
    /* The old page is no longer visible. Drop it before allocating a larger window. */
    heap_caps_free(list);
    int limit = query.id[0] ? 1 : LINK_APPS_MAX;
    size_t per_offer = sizeof *list + sizeof *cards;
    list = heap_caps_malloc(limit * per_offer, MALLOC_CAP_INTERNAL);
    if (!list) {
        set(LINK_STORE_UNREACHABLE, 0);
        return;
    }
    int count = offers(w, &query, limit);
    if (count < 0)
        return;
    if (stop) {
        set(LINK_STORE_CLOSED, 0);
        return;
    }
    if (!count) {
        heap_caps_free(list);
        list = NULL;
    } else {
        if (count < limit) {
            link_app_t *shorter = heap_caps_realloc(list, count * per_offer, MALLOC_CAP_INTERNAL);
            if (shorter)
                list = shorter;
        }
        compare(count);
    }
    files_rest();
    taskENTER_CRITICAL(&lock);
    if (stop || closing) {
        taskEXIT_CRITICAL(&lock);
        return;
    }
    if (!++generation)
        generation++;
    facts.token = generation;
#ifdef SUMIOS_USB_PORTAL
    usb_selection = query.usb;
#endif
    facts.total = w->reader.total;
    facts.apps = list;
    facts.count = (uint8_t)count;
    facts.state = LINK_STORE_READY;
    publish();
}

static void hash(void *context, const void *bytes, size_t size)
{
    psa_hash_update(context, bytes, size);
}

static void progress(uint32_t done, uint32_t size)
{
    taskENTER_CRITICAL(&lock);
    bool shown = done / 1024 == facts.done / 1024 && done != size;
    facts.done = done;
    if (shown)
        taskEXIT_CRITICAL(&lock);
    else
        publish();
}

static bool piece(void *install, const uint8_t *bytes, size_t size)
{
    listing_install_t *in = install;
    if (stop)
        return false;
    apps_lock();
    bool ok = listing_install_piece(in, bytes, size);
    apps_unlock();
    progress(in->writer.done, in->writer.size);
    return ok;
}

static bool card_piece(void *arg, const uint8_t *bytes, size_t size)
{
    work_t *w = arg;
    store_card_t *card = &w->install.card;
    if (stop)
        return false;
    if (!store_card_piece(card, bytes, size)) {
        w->install.failed = true;
        return false;
    }
    progress(card->done, card->app->size);
    return true;
}

/* Hash the file read back from the card before the worker publishes its .app name. */
static bool verify(void *arg, const void *bytes, size_t size)
{
    work_t *w = arg;
    psa_hash_operation_t *h = &w->install.hash;
    if (stop)
        return false;
    if (bytes)
        return psa_hash_update(h, bytes, size) == PSA_SUCCESS;
    uint8_t digest[32];
    size_t n;
    w->install.damaged = psa_hash_finish(h, digest, sizeof digest, &n) != PSA_SUCCESS ||
                         n != sizeof digest ||
                         memcmp(digest, w->install.card.app->sha256, sizeof digest);
    return !w->install.damaged;
}

#ifdef SUMIOS_USB_PORTAL
/* A single bounded mail slot, owned by the worker. The caller never waits for
 * flash, FAT or a free slot. Keep it occupied until the writer consumes it. */
static store_upload_t *upload;
/* A signal can arrive just after the worker leaves. Its storage stays valid,
 * and a future worker always checks the slot again after a wake. */
static StaticSemaphore_t signal_buffer;
static SemaphoreHandle_t signal_ready;

store_usb_result_t store_usb_piece(uint32_t token, uint32_t offset, const void *data, size_t size)
{
    taskENTER_CRITICAL(&lock);
    store_usb_result_t result = STORE_USB_CONFLICT;
    if (usb_selection && busy && installing && !stop && facts.state == LINK_STORE_DOWNLOADING &&
        token && facts.token == token) {
        if (upload)
            result = store_upload_put(upload, token, offset, data, size);
        else if (!offset && !facts.done && data && size && size <= STORE_USB_PIECE_MAX &&
                 size <= list[selected].size)
            result = STORE_USB_BUSY; /* Still preparing the medium. */
    }
    taskEXIT_CRITICAL(&lock);
    if (result == STORE_USB_OK)
        xSemaphoreGive(signal_ready);
    return result;
}

static download_result_t receive(uint32_t size, download_piece_t *write, void *arg)
{
    store_upload_t *slot = heap_caps_malloc(sizeof *slot, MALLOC_CAP_INTERNAL);
    if (!slot)
        return DOWNLOAD_NO_MEMORY;
    if (!signal_ready)
        signal_ready = xSemaphoreCreateBinaryStatic(&signal_buffer);
    slot->size = slot->next = 0;
    slot->total = size;
    taskENTER_CRITICAL(&lock);
    slot->token = facts.token;
    upload = slot;
    taskEXIT_CRITICAL(&lock);
    TickType_t last = xTaskGetTickCount();
    uint32_t done = 0;
    download_result_t result;
    for (;;) {
        TickType_t now = xTaskGetTickCount();
        taskENTER_CRITICAL(&lock);
        size_t n = slot->size;
        if (stop || done == size || (!n && now - last >= pdMS_TO_TICKS(30000))) {
            result = stop ? DOWNLOAD_STOPPED : done == size ? DOWNLOAD_DONE : DOWNLOAD_TIMEOUT;
            upload = NULL;
            taskEXIT_CRITICAL(&lock);
            break;
        }
        taskEXIT_CRITICAL(&lock);
        if (!n) {
            xSemaphoreTake(signal_ready, pdMS_TO_TICKS(250));
            continue;
        }
        bool ok = write(arg, slot->bytes, n);
        taskENTER_CRITICAL(&lock);
        if (!ok)
            upload = NULL;
        slot->size = 0;
        taskEXIT_CRITICAL(&lock);
        if (!ok) {
            result = DOWNLOAD_STOPPED;
            break;
        }
        done += n;
        last = xTaskGetTickCount();
    }
    heap_caps_free(slot);
    return result;
}
#endif

static download_result_t transfer(work_t *w, uint32_t size, download_piece_t *write, void *arg)
{
#ifdef SUMIOS_USB_PORTAL
    if (usb_selection)
        return receive(size, write, arg);
#endif
    download_result_t d = DOWNLOAD_FAILED;
    if (online())
        d = download(w->install.url, size, 5 * 60, write, arg);
    wifi_release();
    return d;
}

static link_store_why_t card_job(work_t *w, int i, bool remove)
{
    const link_app_t *app = &list[i];
    const store_card_info_t *old = &cards[i];
    store_card_t *card = &w->install.card;
    if (remove) {
        if (stop || !store_card_remove(app->id, old))
            return LINK_STORE_CARD_ERROR;
    } else {
        /* Do not publish a new file the launcher could not list. Recheck the
         * actual list after indexing as the folder may also change externally. */
        apps_lock();
        const library_t *l = apps_library();
        bool full = library_count(l) >= SHELL_APPS_MAX && library_find(l, app->id) < 0;
        apps_unlock();
        if (full)
            return LINK_STORE_LIBRARY_FULL;
        if (!store_card_start(card, app, old))
            return LINK_STORE_CARD_ERROR;
        download_result_t d = transfer(w, app->size, card_piece, w);
        if (stop || d != DOWNLOAD_DONE || card->done != app->size) {
            store_card_cancel(card);
            if (stop)
                return LINK_STORE_STOPPED;
            if (w->install.failed)
                return LINK_STORE_CARD_ERROR;
            return d == DOWNLOAD_TOO_LARGE || d == DOWNLOAD_NOT_FOUND ? LINK_STORE_DAMAGED
                                                                       : LINK_STORE_CUT;
        }
        set(LINK_STORE_WRITING, 0);
        if (!store_card_finish(card, verify, w))
            return stop ? LINK_STORE_STOPPED
                        : w->install.damaged ? LINK_STORE_DAMAGED : LINK_STORE_CARD_ERROR;
    }
    /* Closing the store may free the list before the screen can retire the old copy. */
    memcpy(changed_card.id, app->id, sizeof changed_card.id);
    changed_card.previous_crc = old->crc;
    changed_card.previous_size = old->state == STORE_CARD_OWNED ? old->size : 0;
    changed_card.crc = remove ? 0 : card->crc;
    changed_card.remove = remove;
    return 0;
}

static link_store_why_t download_app(work_t *w, int i, bool remove)
{
    const link_app_t *app = &list[i];
    wait_for_update();
    if (stop)
        return LINK_STORE_STOPPED;
    if (remove)
        return card_job(w, i, true);
#ifdef SUMIOS_USB_PORTAL
    if (usb_selection)
        snprintf(w->install.url, URL_SIZE, "usb:%s", app->id);
    else
#endif
    if (strncmp(app->file, "https://", 8))
        snprintf(w->install.url, URL_SIZE, SOURCE "%s", app->file);
    else
        snprintf(w->install.url, URL_SIZE, "%s", app->file);
    psa_hash_operation_t *h = &w->install.hash;
    if (psa_hash_setup(h, PSA_ALG_SHA_256) != PSA_SUCCESS)
        return LINK_STORE_DAMAGED;
    if (app->card)
        return card_job(w, i, false);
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
    in->hash = hash;
    in->context = h;
    download_result_t d = transfer(w, app->size, piece, in);
    ESP_LOGI(TAG, "%s: %d after %lu bytes", w->install.url, d, (unsigned long)in->writer.done);
    uint8_t digest[32];
    size_t n;
    if (psa_hash_finish(h, digest, sizeof digest, &n) != PSA_SUCCESS || n != sizeof digest)
        return LINK_STORE_DAMAGED;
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
    work_t *w = heap_caps_calloc(1, sizeof *w, MALLOC_CAP_INTERNAL);
    int which = (int)(intptr_t)job;
    if (which == JOB_LOOK) {
        if (w)
            look(w);
        else
            set(LINK_STORE_UNREACHABLE, 0);
    } else {
        if (w)
            w->install.hash = psa_hash_operation_init();
        link_store_why_t why = w ? download_app(w, selected, which == JOB_REMOVE)
                                 : LINK_STORE_CUT;
        if (w)
            psa_hash_abort(&w->install.hash);
        if (list[selected].card)
            files_rest();
        /* LINK_STORE_STOPPED is zero too. Only a committed package means success. */
        if (kept < 0 && !changed_card.id[0] && !closing)
            set(LINK_STORE_FAILED, why);
    }
    heap_caps_free(w);
    ESP_LOGI(TAG, "%u bytes of stack never used", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    /* After a close, the list goes with the job. A close after this finds the job gone. */
    taskENTER_CRITICAL(&lock);
    if (closing)
        facts = (link_store_t){.state = LINK_STORE_CLOSED};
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
    installing |= idle && job != JOB_LOOK;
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

void store_peek(link_store_t *out)
{
    taskENTER_CRITICAL(&lock);
    *out = facts;
    taskEXIT_CRITICAL(&lock);
}

static bool request(query_t query)
{
    taskENTER_CRITICAL(&lock);
    requested = query;
    closing = false;
    facts = (link_store_t){.state = LINK_STORE_CONNECTING, .page = query.page};
    bool defer = busy || indexing || changed_card.id[0] || kept >= 0 || removing[0];
    again = defer;
    if (defer)
        stop = true;
    publish();
    if (defer || begin(JOB_LOOK))
        return true;
    set(LINK_STORE_UNREACHABLE, 0);
    return false;
}

bool store_page(uint32_t page)
{
    return page <= LISTING_BYTES_MAX / LINK_APPS_MAX && request((query_t){.page = page});
}

void store_look(void)
{
    store_page(0);
}

static bool select_id(query_t query, const char *id)
{
    if (!id || !*id || strnlen(id, sizeof query.id) >= sizeof query.id ||
        id[strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-")])
        return false;
    strcpy(query.id, id);
    return request(query);
}

bool store_select(const char *id)
{
    return select_id((query_t){0}, id);
}

#ifdef SUMIOS_USB_PORTAL
bool store_select_usb(const char *id)
{
    return select_id((query_t){.usb = true}, id);
}
#endif

static bool change(int app, int job, uint32_t token)
{
    /* A delayed request belongs to exactly one window. Never reuse its array index. */
    if (busy || indexing || !token || facts.token != token || !list || app < 0 ||
        app >= facts.count || store_writing())
        return false;
#ifdef SUMIOS_USB_PORTAL
    /* Every USB transfer needs a fresh selection, including retries. */
    if (usb_selection && facts.state != LINK_STORE_READY)
        return false;
#endif
    const link_app_t *a = &list[app];
    if (a->card_foreign || a->card_error) {
        set(LINK_STORE_FAILED, a->card_foreign ? LINK_STORE_CARD_FOREIGN : LINK_STORE_CARD_ERROR);
        return false;
    }
    if (a->state != LINK_APP_UPDATE &&
        a->state != (job == JOB_REMOVE ? LINK_APP_INSTALLED : LINK_APP_NEW))
        return false;
    selected = app;
    taskENTER_CRITICAL(&lock);
    facts.app = (uint8_t)app;
    facts.done = 0;
    facts.why = 0;
    facts.state = job == JOB_REMOVE ? LINK_STORE_WRITING : LINK_STORE_DOWNLOADING;
    publish();
    if (job == JOB_REMOVE && !a->card) {
        memcpy(removing, a->id, sizeof removing);
        return true;
    }
    if (begin(job))
        return true;
    set(LINK_STORE_FAILED, LINK_STORE_STOPPED);
    return false;
}

bool store_install(int app, uint32_t token)
{
    return change(app, JOB_INSTALL, token);
}

void store_stop(void)
{
    stop = true;
}

bool store_remove(int app, uint32_t token)
{
    return change(app, JOB_REMOVE, token);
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

bool store_settle(bool *refresh)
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
        if (list && !again)
            set(i >= 0 ? LINK_STORE_DONE : LINK_STORE_FAILED, i >= 0 ? 0 : LINK_STORE_DAMAGED);
    }
    if (removing[0]) {
        int i = catalog_find(c, removing);
        if (i >= 0)
            catalog_forget(c, i);
        removing[0] = 0;
        if (list && !again)
            set(i >= 0 ? LINK_STORE_DONE : LINK_STORE_FAILED, i >= 0 ? 0 : LINK_STORE_STOPPED);
    }
    if (changed && list && !again) {
        link_app_t *a = &list[selected];
        listing_compare(a, 1, c, SUMIOS_API);
        a->card = present && !a->have[0];
        taskENTER_CRITICAL(&lock);
        publish();
    }
    if (changed_card.id[0]) {
        int f = catalog_find(c, changed_card.id);
        if (f >= 0 && changed_card.previous_size) {
            const os_package_t *p = catalog_app(c, f);
            if (p->crc == changed_card.previous_crc && p->size == changed_card.previous_size)
                catalog_forget(c, f);
        }
        if (list && !again) {
            link_app_t *a = &list[selected];
            store_card_info_t *info = &cards[selected];
            info->state = changed_card.remove ? STORE_CARD_MISSING : STORE_CARD_OWNED;
            info->size = changed_card.remove ? 0 : a->size;
            info->crc = changed_card.crc;
            if (changed_card.remove) {
                a->have[0] = info->version[0] = 0;
                a->state = a->api <= SUMIOS_API ? LINK_APP_NEW : LINK_APP_TOO_NEW;
            } else {
                memcpy(info->version, a->version, sizeof info->version);
                memcpy(a->have, a->version, sizeof a->have);
                a->state = LINK_APP_INSTALLED;
            }
        }
        indexing = true;
        changed_card.id[0] = 0;
        *refresh = changed = true;
    }
    if (again && !indexing && !changed)
        request(requested);
    return changed;
}

bool store_indexing(void)
{
    return indexing;
}

void store_indexed(bool ok, const uint16_t *listed, int count)
{
    if (!indexing)
        return;
    indexing = false;
    if (again || !list) {
        keyboard_wake();
        return;
    }
    const library_t *l = apps_library();
    int i = library_find(l, list[selected].id);
    if (changed_card.remove) {
        ok = ok && i < 0;
    } else {
        library_cover_file_t file;
        bool visible = false;
        for (int n = 0; n < count; n++)
            visible |= listed[n] == i;
        ok = ok && visible && library_cover_file(l, i, &file) &&
             file.crc == cards[selected].crc && file.size == cards[selected].size &&
             store_card_name(file.name, list[selected].id, file.crc);
    }
    if (!ok) {
        list[selected].card_error = true;
        list[selected].state = LINK_APP_NEW;
    }
    set(ok ? LINK_STORE_DONE : LINK_STORE_FAILED, ok ? 0 : LINK_STORE_CARD_ERROR);
}

bool store_busy(void)
{
    return busy;
}

bool store_writing(void)
{
    taskENTER_CRITICAL(&lock);
    bool writing = installing || kept >= 0 || removing[0] || changed_card.id[0];
    taskEXIT_CRITICAL(&lock);
    return writing;
}
