/* Host doubles for the platform calls made by the OTA worker and trial timers.
 * Jobs run synchronously. Flash, the boot selection and NVS survive a reset.
 * The signature and digest here only check that the correct bytes were used. */
#pragma once

#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#include "radio/radio.h"
#include "system/catalog.h"
#include "system/settings.h"
#include "system/update.h"
#include "test.h"
#include "update/update.h"

#define SUMIOS_HOST_TEST 1
#define SUMIOS_BUILT 1700000000
#define time(p) (SUMIOS_BUILT + 100)
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGE ESP_LOGI
#define ESP_LOGW ESP_LOGI
#define portMUX_TYPE int
#define portMUX_INITIALIZER_UNLOCKED 0
#define taskENTER_CRITICAL(m) ((void)(m))
#define taskEXIT_CRITICAL(m) ((void)(m))
#define pdPASS 1
#define pdMS_TO_TICKS(n) (n)
#define xTaskCreatePinnedToCore(fn, name, size, arg, ...) (fn(arg), pdPASS)
#define vTaskDelete(task) ((void)0)
static _Alignas(max_align_t) unsigned char memory[16384];
#define heap_caps_malloc(n, caps) ((void *)((n) <= sizeof memory ? memory : NULL))
#define heap_caps_free(p) ((void)0)

enum { ESP_OK, ESP_FAIL, ESP_ERR_NOT_FOUND, ESP_ERR_INVALID_ARG, ESP_ERR_NOT_SUPPORTED, ESP_ERR_NVS_NOT_FOUND };
typedef int esp_err_t;
typedef enum {
    ESP_RST_POWERON, ESP_RST_PANIC, ESP_RST_INT_WDT, ESP_RST_TASK_WDT, ESP_RST_WDT,
    ESP_RST_SW, ESP_RST_CPU_LOCKUP
} esp_reset_reason_t;
typedef enum {
    ESP_OTA_IMG_UNDEFINED, ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID,
    ESP_OTA_IMG_ABORTED, ESP_OTA_IMG_INVALID
} esp_ota_img_states_t;
enum { CAPACITY = 4 * UPDATE_SECTOR };
typedef struct {
    uint32_t size;
    const char *label;
    esp_ota_img_states_t state;
    uint8_t bytes[CAPACITY];
} esp_partition_t;
static esp_partition_t banks[2];
static int sim_running, selected;
static esp_reset_reason_t sim_reason;
static struct { char version[32]; } description;
static int state_error, restart_count, erases, sim_checked, choices;
static bool stop_last, fail_choose, fail_commit, fail_confirm, same_slot;
static bool fail_open, fail_pending;
static jmp_buf power;
static int operations, sim_cut;

static void step(void)
{
    if (++operations == sim_cut)
        longjmp(power, 1);
}

#define esp_reset_reason() sim_reason
#define esp_app_get_description() (&description)
#define esp_ota_get_running_partition() (&banks[sim_running])
#define esp_ota_get_next_update_partition(p) (&banks[same_slot ? sim_running : 1 - sim_running])
#define esp_restart() (++restart_count)
#define esp_task_wdt_status(p) ESP_FAIL
#define esp_task_wdt_reset() ((void)0)
#define ESP_ERROR_CHECK(call) do { if ((call) != ESP_OK) longjmp(power, 2); } while (0)

static int esp_ota_get_state_partition(const esp_partition_t *p, esp_ota_img_states_t *state)
{
    if (state_error)
        return state_error;
    *state = p->state;
    return ESP_OK;
}

static int esp_partition_erase_range(const esp_partition_t *p, uint32_t at, uint32_t size)
{
    CHECK(p == &banks[1 - sim_running]);
    CHECK(at % UPDATE_SECTOR == 0 && size == UPDATE_SECTOR && at + size <= p->size);
    erases++;
    uint8_t *dest = banks[1 - sim_running].bytes + at;
    memset(dest, 0xff, size / 2);
    step();
    memset(dest, 0xff, size);
    step();
    return ESP_OK;
}

static int esp_partition_write(const esp_partition_t *p, uint32_t at, const void *data, size_t n)
{
    CHECK(p == &banks[1 - sim_running]);
    CHECK(at + n <= p->size);
    uint8_t *dest = banks[1 - sim_running].bytes + at;
    for (size_t i = 0; i < n; i++) {
        CHECK_EQ(dest[i], 255);
        dest[i] = ((const uint8_t *)data)[i];
        if (i == n / 2)
            step();
    }
    step();
    return ESP_OK;
}

static int esp_partition_read(const esp_partition_t *p, uint32_t at, void *data, size_t n)
{
    CHECK(p == &banks[1 - sim_running]);
    CHECK(at + n <= p->size);
    memcpy(data, p->bytes + at, n);
    sim_checked += n;
    if (stop_last && n < UPDATE_SECTOR)
        update_stop();
    step();
    return ESP_OK;
}

/* Durable key/value writes, including the interval before the next commit. */
typedef int nvs_handle_t;
static struct {
    char pending[32], notes[340], failed[32], cut[32];
} nv;
#define nvs_open_from_partition(part, space, mode, handle) ((void)(part), *(handle) = 1, fail_open ? ESP_FAIL : ESP_OK)
#define nvs_get_u8(...) ESP_ERR_NOT_FOUND
#define nvs_set_u8(...) ESP_OK

static char *record(const char *key)
{
    if (!strcmp(key, "pending"))
        return nv.pending;
    if (!strcmp(key, "notes"))
        return nv.notes;
    if (!strcmp(key, "failed"))
        return nv.failed;
    CHECK(!strcmp(key, "cut"));
    return nv.cut;
}

static int nvs_get_str(nvs_handle_t handle, const char *key, char *out, size_t *n)
{
    CHECK_EQ(handle, 1);
    const char *value = record(key);
    if (fail_pending && !strcmp(key, "pending"))
        return ESP_FAIL;
    if (!*value)
        return ESP_ERR_NVS_NOT_FOUND;
    if (strlen(value) >= *n)
        return ESP_FAIL;
    strcpy(out, value);
    return ESP_OK;
}

static int nvs_set_str(nvs_handle_t handle, const char *key, const char *value)
{
    CHECK_EQ(handle, 1);
    strcpy(record(key), value);
    step();
    return ESP_OK;
}

#define nvs_erase_key(handle, key) ((void)nvs_set_str(handle, key, ""))
static int nvs_commit(nvs_handle_t handle)
{
    CHECK_EQ(handle, 1);
    step();
    return fail_commit ? ESP_FAIL : ESP_OK;
}

static int esp_ota_set_boot_partition(const esp_partition_t *p)
{
    choices++;
    CHECK(p == &banks[1 - sim_running]);
    CHECK(nv.pending[0] && nv.notes[0]);
    if (fail_choose)
        return ESP_FAIL;
    selected = 1 - sim_running;
    banks[selected].state = ESP_OTA_IMG_NEW;
    step();
    return ESP_OK;
}

static int esp_ota_mark_app_valid_cancel_rollback(void)
{
    CHECK_EQ(banks[sim_running].state, ESP_OTA_IMG_PENDING_VERIFY);
    if (fail_confirm)
        return ESP_FAIL;
    banks[sim_running].state = ESP_OTA_IMG_VALID;
    return ESP_OK;
}

typedef void (*esp_timer_cb_t)(void *);
typedef esp_timer_cb_t esp_timer_handle_t;
typedef struct { esp_timer_cb_t callback; const char *name; } esp_timer_create_args_t;
static int64_t sim_now, sim_due;
#define esp_timer_get_time() sim_now
#define esp_timer_create(args, out) (*(out) = (args)->callback, ESP_OK)
#define esp_timer_start_once(t, us) (sim_due = sim_now + (us), ESP_OK)
#define esp_timer_delete(t) ((t) = NULL)
#define esp_timer_stop(t) (sim_due = 0)

static void advance(int64_t us);
#define vTaskDelay(ms) advance(1000LL * (ms))

typedef uint32_t psa_hash_operation_t;
typedef int psa_key_attributes_t;
typedef int psa_key_id_t;
#define PSA_SUCCESS 0
#define PSA_KEY_ATTRIBUTES_INIT 0
#define psa_set_key_type(a, t) ((void)(a))
#define psa_set_key_bits(a, b) ((void)0)
#define psa_set_key_usage_flags(a, u) ((void)0)
#define psa_set_key_algorithm(a, alg) ((void)0)
#define psa_import_key(a, bytes, size, id) (*(id) = (bytes)[0], PSA_SUCCESS)
#define psa_verify_hash(id, alg, hash, n, sig, size) ((id) != 4 || memcmp(hash, sig, n))
#define psa_destroy_key(id) ((void)(id))
#define psa_hash_operation_init() 0
#define psa_hash_abort(h) ((void)0)
#define psa_hash_setup(h, alg) ((void)0)
#define psa_hash_update(h, data, size) (*(h) = catalog_crc(*(h), data, size))
static int psa_hash_finish(const uint32_t *hash, uint8_t *out, size_t n, size_t *used)
{
    CHECK_EQ(n, 32);
    *used = n;
    for (size_t i = 0; i < n; i++)
        out[i] = (uint8_t)(*hash >> (8 * (i % 4)));
    return PSA_SUCCESS;
}
