/* The device's part of system updates: the free slot, SHA-256 and ECDSA through PSA, the card, the
 * network, what the settings remember, and the task that does the work. components/update has
 * the rest, tested on a computer. */
#include "system/update.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "board/battery.h"
#include "sumios/files.h"
#ifndef SUMIOS_HOST_TEST
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "psa/crypto.h"
#endif
#include "radio/radio.h"
#include "system/catalog.h"
#include "system/play.h"
#include "system/settings.h"
#include "system/slots.h"
#include "system/store.h"
#include "update/update.h"
#include "vpn/vpn.h"

/* The board updates have to be made for. */
#define CHANNELS "https://raw.githubusercontent.com/" UPDATE_REPOSITORY "/HEAD/updates/"
#define BOARD    "cardputer-adv"
/* Update files in the root of the card: sumios-<version>.update. */
#define FILE_START "sumios-"
#define FILE_END   ".update"

#define DAY_US    (24 * 3600 * 1000000LL)
#define RETRY_US  (3600 * 1000000LL)
#define ONLINE_MS 20000
#define CLOCK_MS  10000 /* For the clock to be set from the network, once online. */

/* The task needs 6 KB for a download and little for itself. Its buffers are taken from the heap. */
enum { STACK = 8192, PRIORITY = 3, CORE = 0, PIECE = 4096, BATTERY_MIN = 20, NOTES_MAX = 340 };
/* A folder and sumios-<version>.update. */
enum { PATH_SIZE = 80 };
enum { JOB_LOOK, JOB_DAILY, JOB_INSTALL };
/* The switch Test versions as stored: never set, off or on. */
enum { TEST_UNSET, TEST_OFF, TEST_ON };

static const char TAG[] = "update", PARTITION[] = "settings";

/* The public keys that sign updates, as tools/release/keys.py prints them: 0x04, x and y. The first
 * is for daily use, the second is kept somewhere else. A row of zeros is no key. */
static const uint8_t KEYS[][65] = {
    /* daily */
    {0x04, 0x10, 0xd5, 0x43, 0x01, 0xf0, 0x5a, 0x12, 0x08, 0xfd, 0x69, 0x4c, 0x04,
     0x11, 0xfc, 0xa4, 0x4f, 0x3d, 0xb5, 0x88, 0xd6, 0x63, 0x9d, 0xaf, 0xbd, 0xe9,
     0x6a, 0x2a, 0x2a, 0x99, 0x7e, 0xde, 0x5d, 0xe5, 0xc8, 0xf6, 0xa5, 0x1f, 0xa8,
     0x4b, 0xaf, 0xc2, 0x2c, 0xcd, 0x0f, 0x5b, 0xaf, 0xa3, 0xd8, 0x82, 0xbd, 0x28,
     0xc0, 0x38, 0x3d, 0x0d, 0x7f, 0xf4, 0xba, 0xbc, 0xba, 0xbf, 0x4e, 0x77, 0x5c},
    /* spare */
    {0x04, 0xf5, 0xa8, 0xb5, 0x64, 0x7a, 0x96, 0x25, 0xf3, 0xbb, 0xb0, 0x4b, 0xbb,
     0x33, 0x4f, 0xe3, 0x95, 0xfa, 0x63, 0x63, 0x95, 0xe6, 0x63, 0xa5, 0xb9, 0x3b,
     0x9e, 0x2e, 0x1a, 0x57, 0xd5, 0x0a, 0x04, 0xd6, 0x0a, 0x4d, 0x04, 0x6c, 0x53,
     0xe0, 0x81, 0x60, 0x47, 0x1b, 0xee, 0x42, 0x89, 0x45, 0x1f, 0xae, 0xf4, 0x4a,
     0xd8, 0x27, 0xbb, 0xad, 0x52, 0xc2, 0xf8, 0x5c, 0x01, 0xb8, 0x18, 0xc9, 0x01},
#ifdef SUMIOS_TEST_KEY
    /* Given only to a build for the device tests, which a release refuses. */
    {SUMIOS_TEST_KEY},
#endif
};

/* What a job takes from the heap while it runs. */
typedef struct {
    uint8_t buffer[PIECE];
    update_file_t file;
    update_description_t best;
    os_entry_t entry;
    wifi_facts_t wifi;
    char path[PATH_SIZE];
} work_t;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static link_update_t facts; /* Under the lock, with `version`. */
static uint32_t version, copied;
static void (*changed)(void);
static bool busy;
static volatile bool stop;
static const char *folder = "/";
static int64_t daily_at;

static nvs_handle_t store;
static bool stored, uncertain_boot;
static uint8_t test;
static char failed[LINK_VERSION_MAX + 1]; /* The version that did not start, or "". */

static update_news_t news;
static char news_version[LINK_VERSION_MAX + 1], news_notes[NOTES_MAX];

/* What was found: its description, and where it lies on the card. */
static update_description_t found;
static bool found_card;
static char found_path[PATH_SIZE];

static const esp_partition_t *slot;
static psa_hash_operation_t hashing;
static update_error_t written; /* Why a piece of a download was not written. */

/* --- Facts --- */

static void publish(void)
{
    version++;
    taskEXIT_CRITICAL(&lock);
    if (changed)
        changed();
}

static void set(link_update_state_t state, link_update_why_t why)
{
    taskENTER_CRITICAL(&lock);
    facts.state = (uint8_t)state;
    facts.why = (uint8_t)why;
    publish();
}

static void progress(uint32_t done, uint32_t total)
{
    uint8_t percent = (uint8_t)((uint64_t)done * 100 / total);
    taskENTER_CRITICAL(&lock);
    if (percent == facts.percent) {
        taskEXIT_CRITICAL(&lock);
        return;
    }
    facts.percent = percent;
    publish();
}

static bool test_on(void)
{
    return test == TEST_UNSET ? strchr(esp_app_get_description()->version, '-') != NULL
                              : test == TEST_ON;
}

/* --- What the device does for components/update --- */

static uint32_t keys(void)
{
    uint32_t bits = 0;
    for (size_t k = 0; k < sizeof KEYS / sizeof *KEYS; k++)
        bits |= (uint32_t)(KEYS[k][0] == 0x04) << k;
    return bits;
}

static bool verify(void *context, int key, const uint8_t digest[32], const uint8_t rs[64])
{
    (void)context;
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_bits(&a, 256);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_VERIFY_HASH);
    psa_set_key_algorithm(&a, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
    psa_key_id_t id;
    if (psa_import_key(&a, KEYS[key], sizeof KEYS[key], &id) != PSA_SUCCESS)
        return false;
    bool ok =
        psa_verify_hash(id, PSA_ALG_ECDSA(PSA_ALG_SHA_256), digest, 32, rs, 64) == PSA_SUCCESS;
    psa_destroy_key(id);
    return ok;
}

static void hash_start(void *context)
{
    (void)context;
    psa_hash_abort(&hashing);
    hashing = psa_hash_operation_init();
    psa_hash_setup(&hashing, PSA_ALG_SHA_256);
}

static void hash_add(void *context, const void *data, size_t size)
{
    (void)context;
    psa_hash_update(&hashing, data, size);
}

/* A hash that failed gives zeros, which no signed description names. */
static void hash_end(void *context, uint8_t digest[32])
{
    (void)context;
    size_t n;
    if (psa_hash_finish(&hashing, digest, 32, &n) != PSA_SUCCESS || n != 32)
        memset(digest, 0, 32);
}

/* One sector of 4 KB at a time, as components/update asks, never a block of 64 KB: the sound
 * queue covers the first, not the second. */
static bool erase(void *context, uint32_t at, uint32_t size)
{
    (void)context;
    return esp_partition_erase_range(slot, at, size) == ESP_OK;
}

static bool write(void *context, uint32_t at, const void *data, size_t size)
{
    (void)context;
    return esp_partition_write(slot, at, data, size) == ESP_OK;
}

static bool read(void *context, uint32_t at, void *data, size_t size)
{
    (void)context;
    return esp_partition_read(slot, at, data, size) == ESP_OK;
}

static update_io_t io = {
    .verify = verify,
    .hash_start = hash_start,
    .hash_add = hash_add,
    .hash_end = hash_end,
    .erase = erase,
    .write = write,
    .read = read,
};

/* The slot that is not running, never the running one. False when there is none. */
static bool free_slot(void)
{
    slot = esp_ota_get_next_update_partition(NULL);
    io.keys = keys();
    io.slot = slot ? (uint32_t)slot->size : 0;
    return slot && slot != esp_ota_get_running_partition();
}

static link_update_why_t why(update_error_t e)
{
    static const uint8_t WHY[] = {
        [UPDATE_NO_KEYS] = LINK_UPDATE_NO_KEYS,
        [UPDATE_UNKNOWN_FORMAT] = LINK_UPDATE_UNTRUSTED,
        [UPDATE_UNKNOWN_KEY] = LINK_UPDATE_UNTRUSTED,
        [UPDATE_BAD_SIGNATURE] = LINK_UPDATE_UNTRUSTED,
        [UPDATE_BAD_DESCRIPTION] = LINK_UPDATE_DAMAGED,
        [UPDATE_WRONG_BOARD] = LINK_UPDATE_OTHER_BOARD,
        [UPDATE_TOO_LARGE] = LINK_UPDATE_TOO_LARGE,
        [UPDATE_DAMAGED] = LINK_UPDATE_DAMAGED,
        [UPDATE_CUT] = LINK_UPDATE_DAMAGED,
        [UPDATE_FLASH] = LINK_UPDATE_FLASH,
        [UPDATE_STOPPED] = LINK_UPDATE_STOPPED,
        [UPDATE_EXPIRED] = LINK_UPDATE_STALE,
        [UPDATE_NO_TIME] = LINK_UPDATE_STALE,
    };
    return (link_update_why_t)WHY[e];
}

/* --- The card --- */

static bool going_on(void *context, uint32_t checked)
{
    (void)context;
    progress(found.size + checked, 2 * found.size);
    return !stop;
}

/* Reads an update file up to its image, or with `install` through it into the free slot and back.
 * An install takes only the version that was found there. */
static update_error_t from_card(work_t *w, const char *path, bool install)
{
    update_file_t *f = &w->file;
    os_file_t *file = os_open(path, OS_READ);
    if (!file)
        return UPDATE_CUT;
    update_file_start(f, &io, BOARD, false);
    update_error_t e = UPDATE_OK;
    for (size_t n = PIECE; n == PIECE && !e;) {
        n = os_read(file, w->buffer, PIECE);
        size_t used = update_file_feed(f, w->buffer, n);
        if (f->stage == UPDATE_FILE_IMAGE && !f->install) {
            if (!install)
                break;
            /* The card could have changed since the owner saw the offer. */
            if (strcmp(f->d.version, found.version) || f->d.size != found.size ||
                memcmp(f->d.sha256, found.sha256, sizeof found.sha256)) {
                e = UPDATE_DAMAGED;
                break;
            }
            f->install = true;
            update_file_feed(f, w->buffer + used, n - used);
        }
        if (f->stage == UPDATE_FILE_FAILED)
            e = f->error;
        else if (install && stop)
            e = UPDATE_STOPPED;
        else if (install)
            progress(f->w.at, 2 * found.size);
    }
    os_close(file);
    if (e || !install)
        return e ? e : f->stage == UPDATE_FILE_IMAGE ? UPDATE_OK : UPDATE_CUT;
    return update_file_check(f, w->buffer, PIECE, going_on, NULL);
}

static bool file_name(const char *name)
{
    size_t n = strlen(name), start = strlen(FILE_START), end = strlen(FILE_END);
    return n > start + end && n - start - end <= LINK_VERSION_MAX &&
           !strncmp(name, FILE_START, start) && !strcmp(name + n - end, FILE_END);
}

/* The newest update file that is checked and fits this board, into w->best. Its offer, or
 * UPDATE_NONE and the first error. */
static update_offer_t look_on_card(work_t *w, const char *running, update_error_t *error)
{
    update_offer_t best = UPDATE_NONE;
    /* A folder is opened without a / at its end, which the card does not take. */
    size_t n = strlen(folder);
    const char *between = n && folder[n - 1] == '/' ? "" : "/";
    os_folder_t *list = os_folder_open(folder);
    while (list && os_folder_next(list, &w->entry)) {
        if (w->entry.folder || !file_name(w->entry.name))
            continue;
        char path[sizeof w->path];
        if (snprintf(path, sizeof path, "%s%s%s", folder, between, w->entry.name) >=
            (int)sizeof path)
            continue;
        update_error_t e = from_card(w, path, false);
        if (e) {
            ESP_LOGW(TAG, "%s: refused (%d)", path, e);
            *error = *error ? *error : e;
            continue;
        }
        const update_description_t *d = &w->file.d;
        update_offer_t o =
            update_offer(d, catalog_compare(d->version, running), true, true, failed);
        if (o != UPDATE_NONE &&
            (best == UPDATE_NONE || catalog_compare(d->version, w->best.version) > 0)) {
            best = o;
            w->best = *d;
            memcpy(w->path, path, sizeof w->path);
        }
    }
    if (list)
        os_folder_close(list);
    return best;
}

/* --- The network --- */

typedef struct {
    uint8_t *to;
    size_t size, room;
} into_t;

static bool collect(void *context, const uint8_t *bytes, size_t size)
{
    into_t *into = context;
    if (size > into->room - into->size)
        return false;
    memcpy(into->to + into->size, bytes, size);
    into->size += size;
    return true;
}

/* Holds Wi-Fi and waits until it is online, unless it is off in Settings. The caller releases
 * it. */
static bool online(work_t *w)
{
    wifi_hold();
    if (!settings_current()->wifi)
        return false;
    w->wifi.version = 0;
    for (int ms = 0; ms < ONLINE_MS; ms += 100) {
        wifi_facts(&w->wifi);
        if (w->wifi.state == RADIO_ONLINE)
            return true;
        if (w->wifi.state == RADIO_FAILED && ms > 1000)
            return false;
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    return false;
}

/* The time in UTC seconds from a clock set by the network, or 0. Waits a little for the clock to be
 * set, which it may be just after going online. */
static uint32_t network_time(work_t *w)
{
    uint32_t now = update_now(time(NULL), w->wifi.synced, SUMIOS_BUILT);
    for (int ms = 0; !now && ms < CLOCK_MS; ms += 100) {
        vTaskDelay(pdMS_TO_TICKS(100));
        wifi_facts(&w->wifi);
        now = update_now(time(NULL), w->wifi.synced, SUMIOS_BUILT);
    }
    return now;
}

/* The description of the channel, into `out`. UPDATE_OK, UPDATE_STOPPED for nothing there, or why
 * not, such as a list past its time; `offline` says that there was no network at all. */
static update_error_t look_online(work_t *w, update_description_t *out, bool *offline)
{
    char url[sizeof CHANNELS + 16];
    const char *channel = test_on() ? "test" : "stable";
    update_file_t *f = &w->file;
    into_t text = {(uint8_t *)f->text, 0, sizeof f->text};
    into_t sig = {f->signature, 0, sizeof f->signature};
    update_error_t e = UPDATE_CUT;
    *offline = !online(w);
    if (!*offline) {
        snprintf(url, sizeof url, CHANNELS "%s.json", channel);
        download_result_t r = download(url, sizeof f->text, 20, collect, &text);
        if (r == DOWNLOAD_DONE) {
            snprintf(url, sizeof url, CHANNELS "%s.json.sig", channel);
            r = download(url, sizeof f->signature, 20, collect, &sig);
        }
        if (r == DOWNLOAD_NOT_FOUND)
            e = UPDATE_STOPPED;
        else if (r == DOWNLOAD_DONE)
            e = update_trust(&io, BOARD, f->text, text.size, f->signature, sig.size, out);
        if (!e)
            e = update_fresh(out, SUMIOS_BUILT, network_time(w));
        ESP_LOGI(TAG, "%s: %d, %d", url, r, e);
    }
    wifi_release();
    return e;
}

/* --- Jobs --- */

static void offer(const update_description_t *d, update_offer_t o, bool card, const char *path)
{
    found = *d;
    found_card = card;
    if (card)
        memcpy(found_path, path, sizeof found_path);
    taskENTER_CRITICAL(&lock);
    facts.state = LINK_UPDATE_FOUND;
    facts.card = card;
    facts.failed = o == UPDATE_FAILED;
    memcpy(facts.version, d->version, sizeof facts.version);
    facts.notes = d->notes;
    memcpy(facts.note, d->note, sizeof facts.note);
    publish();
}

static void look(work_t *w, bool asked)
{
    const char *running = esp_app_get_description()->version;
    update_error_t card_error = UPDATE_OK, net_error;
    update_description_t net;
    bool offline;
    if (!free_slot() || !io.keys) {
        if (asked)
            set(LINK_UPDATE_FAILED, io.keys ? LINK_UPDATE_NOT_NOW : LINK_UPDATE_NO_KEYS);
        return;
    }
    update_offer_t card = asked ? look_on_card(w, running, &card_error) : UPDATE_NONE;
    net_error = look_online(w, &net, &offline);
    update_offer_t online = UPDATE_NONE;
    if (!net_error) {
        online =
            update_offer(&net, catalog_compare(net.version, running), false, test_on(), failed);
        if (online == UPDATE_FAILED && !asked)
            online = UPDATE_NONE;
    }
    ESP_LOGI(TAG, "card %d, online %d (%d)", card, online, net_error);
    if (!asked && net_error == UPDATE_NO_TIME) {
        /* Not a look at all: the clock may be set by the next try. */
        taskENTER_CRITICAL(&lock);
        daily_at = esp_timer_get_time() + RETRY_US;
        taskEXIT_CRITICAL(&lock);
    }
    if (online != UPDATE_NONE &&
        (card == UPDATE_NONE || catalog_compare(net.version, w->best.version) > 0)) {
        if (asked || facts.state != LINK_UPDATE_FOUND ||
            catalog_compare(net.version, found.version) > 0)
            offer(&net, online, false, NULL);
    } else if (card != UPDATE_NONE) {
        offer(&w->best, card, true, w->path);
    } else if (asked) {
        /* A file on the card that was refused says why first: somebody put it there. */
        if (card_error)
            set(LINK_UPDATE_FAILED, why(card_error));
        else if (offline)
            set(LINK_UPDATE_FAILED, LINK_UPDATE_OFFLINE);
        else if (net_error == UPDATE_CUT)
            set(LINK_UPDATE_FAILED, LINK_UPDATE_DOWNLOAD);
        else if (net_error && net_error != UPDATE_STOPPED)
            set(LINK_UPDATE_FAILED, why(net_error));
        else
            set(LINK_UPDATE_NEWEST, 0);
    }
}

static bool write_piece(void *context, const uint8_t *bytes, size_t size)
{
    update_writer_t *w = context;
    written = stop ? UPDATE_STOPPED : update_write(w, bytes, size);
    if (written)
        return false;
    progress(w->at, 2 * found.size);
    return true;
}

static update_error_t download_image(work_t *w)
{
    update_writer_t *writer = &w->file.w;
    update_write_start(writer, &io, &found);
    written = UPDATE_OK;
    if (!online(w)) {
        wifi_release();
        return UPDATE_CUT;
    }
    download_result_t r = download(found.url, found.size, 15 * 60, write_piece, writer);
    wifi_release();
    ESP_LOGI(TAG, "%s: %d after %lu bytes", found.url, r, (unsigned long)writer->at);
    if (written)
        return written;
    if (r == DOWNLOAD_TOO_LARGE)
        return UPDATE_DAMAGED;
    if (r != DOWNLOAD_DONE)
        return UPDATE_CUT;
    return update_check(writer, w->buffer, PIECE, going_on, NULL);
}

/* Joins the notes into one text, for the dialog after the restart. */
static void join_notes(char *out, size_t size, const update_description_t *d)
{
    out[0] = 0;
    for (int i = 0; i < d->notes; i++) {
        size_t n = strlen(out), last = strlen(d->note[i]) - 1;
        bool stop_mark = strchr(".!?", d->note[i][last]) != NULL;
        snprintf(out + n, size - n, "%s%s%s", n ? " " : "", d->note[i], stop_mark ? "" : ".");
    }
}

/* Remembers what is about to start, then makes it start next. The record goes first: the start
 * after a loss of power in between finds the record and a slot that was never chosen. */
static bool choose(void)
{
    char notes[NOTES_MAX];
    join_notes(notes, sizeof notes, &found);
    bool ok = stored && nvs_set_str(store, "pending", found.version) == ESP_OK &&
              nvs_set_str(store, "notes", notes) == ESP_OK && nvs_commit(store) == ESP_OK;
    esp_err_t err = ok ? esp_ota_set_boot_partition(slot) : ESP_FAIL;
    if (err == ESP_OK)
        return true;
    ESP_LOGE(TAG, "could not choose %s: %s", slot->label, esp_err_to_name(err));
    if (stored) {
        nvs_erase_key(store, "pending");
        nvs_commit(store);
    }
    return false;
}

/* Checking a candidate must never overwrite the fallback for an unconfirmed
 * boot. A factory installation can legitimately have no otadata record. */
static bool can_install(void)
{
    if (!stored || uncertain_boot || slots_on_trial() || !free_slot())
        return false;
    esp_ota_img_states_t state;
    esp_err_t err = esp_ota_get_state_partition(esp_ota_get_running_partition(), &state);
    return err == ESP_ERR_NOT_FOUND ||
           (err == ESP_OK && (state == ESP_OTA_IMG_VALID || state == ESP_OTA_IMG_UNDEFINED));
}

static void install(work_t *w)
{
    if (battery_percent() < BATTERY_MIN) {
        set(LINK_UPDATE_FAILED, LINK_UPDATE_BATTERY);
        return;
    }
    if (!can_install()) {
        set(LINK_UPDATE_FAILED, LINK_UPDATE_NOT_NOW);
        return;
    }
    if (found.size > io.slot) {
        set(LINK_UPDATE_FAILED, LINK_UPDATE_TOO_LARGE);
        return;
    }
    /* Never an older version or the same one, whatever offered it. */
    if (catalog_compare(found.version, esp_app_get_description()->version) <= 0) {
        set(LINK_UPDATE_FAILED, LINK_UPDATE_NOT_NOW);
        return;
    }
    play_stop();
    ESP_LOGI(TAG, "installing %s from %s into %s", found.version,
             found_card ? found_path : found.url, slot->label);
    update_error_t e = found_card ? from_card(w, found_path, true) : download_image(w);
    if (!e && stop) /* A stop during the very last readback still counts. */
        e = UPDATE_STOPPED;
    if (e) {
        ESP_LOGW(TAG, "not installed (%d)", e);
        set(LINK_UPDATE_FAILED, e == UPDATE_CUT && !found_card ? LINK_UPDATE_DOWNLOAD : why(e));
        return;
    }
    if (!choose()) {
        set(LINK_UPDATE_FAILED, LINK_UPDATE_FLASH);
        return;
    }
    ESP_LOGI(TAG, "%s is written, checked and starts next", found.version);
    set(LINK_UPDATE_RESTARTING, 0);
    vTaskDelay(pdMS_TO_TICKS(1500));
    slots_restart();
}

static void work(void *job)
{
    work_t *w = heap_caps_malloc(sizeof *w, MALLOC_CAP_INTERNAL);
    int which = (int)(intptr_t)job;
    if (!w) {
        if (which != JOB_DAILY)
            set(LINK_UPDATE_FAILED, LINK_UPDATE_NOT_NOW);
    } else if (which == JOB_INSTALL) {
        install(w);
    } else {
        look(w, which == JOB_LOOK);
    }
    heap_caps_free(w);
    ESP_LOGI(TAG, "%u bytes of stack never used", (unsigned)uxTaskGetStackHighWaterMark(NULL));
    taskENTER_CRITICAL(&lock);
    busy = false;
    taskEXIT_CRITICAL(&lock);
    vTaskDelete(NULL);
}

/* Starts `job` unless one runs. */
static bool begin(int job, link_update_state_t state)
{
    taskENTER_CRITICAL(&lock);
    bool idle = !busy && (job != JOB_INSTALL || facts.state == LINK_UPDATE_FOUND) &&
                (job != JOB_DAILY || !store_busy());
    busy |= idle;
    taskEXIT_CRITICAL(&lock);
    if (!idle)
        return false;
    stop = false;
    if (job != JOB_DAILY) {
        taskENTER_CRITICAL(&lock);
        facts.percent = 0;
        taskEXIT_CRITICAL(&lock);
        set(state, 0);
    }
    if (xTaskCreatePinnedToCore(work, "update", STACK, (void *)(intptr_t)job, PRIORITY, NULL,
                                CORE) == pdPASS)
        return true;
    taskENTER_CRITICAL(&lock);
    busy = false;
    taskEXIT_CRITICAL(&lock);
    if (job != JOB_DAILY)
        set(LINK_UPDATE_FAILED, LINK_UPDATE_NOT_NOW);
    return false;
}

void update_look(void)
{
    begin(JOB_LOOK, LINK_UPDATE_LOOKING);
}

void update_daily(int64_t now)
{
    taskENTER_CRITICAL(&lock);
    bool due = now >= daily_at;
    taskEXIT_CRITICAL(&lock);
    /* A daily HTTPS check can take 50 KiB just as the VPN gets an address.
     * Leave the deadline due, so the first online frame after shutdown retries. */
    if (!due || vpn_busy())
        return;
    /* Set before the job starts, which may set it again. */
    taskENTER_CRITICAL(&lock);
    daily_at = now + DAY_US;
    taskEXIT_CRITICAL(&lock);
    if (!begin(JOB_DAILY, 0)) {
        taskENTER_CRITICAL(&lock);
        daily_at = now + RETRY_US;
        taskEXIT_CRITICAL(&lock);
    }
}

void update_install(void)
{
    begin(JOB_INSTALL, LINK_UPDATE_INSTALLING);
}

void update_stop(void)
{
    stop = true;
}

bool update_busy(void)
{
    return busy;
}

void update_folder(const char *path)
{
    folder = path;
}

void update_test_versions(bool on)
{
    test = on ? TEST_ON : TEST_OFF;
    if (stored && nvs_set_u8(store, "test", test) == ESP_OK)
        nvs_commit(store);
    taskENTER_CRITICAL(&lock);
    facts.test = on;
    publish();
}

bool update_facts(link_update_t *out)
{
    taskENTER_CRITICAL(&lock);
    bool fresh = copied != version;
    if (fresh)
        *out = facts;
    copied = version;
    taskEXIT_CRITICAL(&lock);
    return fresh;
}

/* --- Starts --- */

static bool read_text(const char *key, char *out, size_t size)
{
    esp_err_t err = stored ? nvs_get_str(store, key, out, &size) : ESP_FAIL;
    if (err != ESP_OK)
        out[0] = 0;
    return err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
}

/* A crash, a watchdog or giving up: the new system failed. Anything else cut it off. */
static bool failure(esp_reset_reason_t r)
{
    return r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT ||
           r == ESP_RST_WDT || r == ESP_RST_SW || r == ESP_RST_CPU_LOCKUP;
}

/* The update that was to start, which is not this system: did it run and fail, lose power, or was
 * it never chosen? */
static void came_back(const char *pending)
{
    const esp_partition_t *other = esp_ota_get_next_update_partition(NULL);
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    if (!other || esp_ota_get_state_partition(other, &state) != ESP_OK ||
        (state != ESP_OTA_IMG_ABORTED && state != ESP_OTA_IMG_INVALID))
        return;
    char cut[LINK_VERSION_MAX + 1];
    read_text("cut", cut, sizeof cut);
    esp_reset_reason_t reason = esp_reset_reason();
    /* Power lost twice in a row counts as a failure. */
    bool gave_up = failure(reason) || !strcmp(cut, pending);
    news = gave_up ? UPDATE_NEWS_FAILED : UPDATE_NEWS_LOST_POWER;
    memcpy(news_version, pending, sizeof news_version);
    if (gave_up) {
        memcpy(failed, pending, sizeof failed);
        nvs_set_str(store, "failed", failed);
        nvs_erase_key(store, "cut");
    } else {
        nvs_set_str(store, "cut", pending);
    }
    ESP_LOGW(TAG, "%s did not stay, reset reason %d: %s", pending, reason,
             gave_up ? "it failed" : "it lost power");
}

void update_start(void (*on_change)(void))
{
    char pending[LINK_VERSION_MAX + 1];
    const char *running = esp_app_get_description()->version;
    changed = on_change;
    stored = nvs_open_from_partition(PARTITION, "update", NVS_READWRITE, &store) == ESP_OK;
    if (!stored || nvs_get_u8(store, "test", &test) != ESP_OK || test > TEST_ON)
        test = TEST_UNSET;
    read_text("failed", failed, sizeof failed);
    uncertain_boot = !read_text("pending", pending, sizeof pending);
    facts.test = test_on();
    if (!pending[0])
        return;
    if (!strcmp(pending, running)) {
        /* Missing otadata is normal on a fresh install without a pending
         * update. For a known candidate, only a trial or a confirmed image
         * can account for this boot. Otherwise preserve the fallback slot. */
        if (!slots_on_trial()) {
            esp_ota_img_states_t state;
            if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) != ESP_OK ||
                state != ESP_OTA_IMG_VALID) {
                uncertain_boot = true;
                return;
            }
        }
        /* Told once the trial is over, and forgotten only then. */
        news = UPDATE_NEWS_DONE;
        memcpy(news_version, pending, sizeof news_version);
        read_text("notes", news_notes, sizeof news_notes);
        return;
    }
    came_back(pending);
    nvs_erase_key(store, "pending");
    nvs_erase_key(store, "notes");
    nvs_commit(store);
}

update_news_t update_news(char version_out[LINK_VERSION_MAX + 1], char *notes, size_t size)
{
    update_news_t n = news;
    if (n == UPDATE_NEWS_NONE || slots_on_trial())
        return UPDATE_NEWS_NONE;
    news = UPDATE_NEWS_NONE;
    memcpy(version_out, news_version, LINK_VERSION_MAX + 1);
    snprintf(notes, size, "%s", news_notes);
    if (n == UPDATE_NEWS_DONE && stored) {
        nvs_erase_key(store, "pending");
        nvs_erase_key(store, "notes");
        nvs_erase_key(store, "cut");
        if (!strcmp(failed, news_version)) {
            failed[0] = 0;
            nvs_erase_key(store, "failed");
        }
        nvs_commit(store);
    }
    return n;
}
