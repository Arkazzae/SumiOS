/* The system calls the release Weather files make, on the native build.
 *
 * Native versions: malloc and free on two fixed blocks, NVS on the native
 * settings store, keyboard_wake as a flag the runtime turns into a
 * redraw. strtod and snprintf come from decimal.c and format.c through
 * -D at compile time, lround from the toolchain's libm.
 *
 * wifi_* and settings_current ask the Wi-Fi manager (wifi/manager.c) in a
 * build with S3_WIFI. Without a radio they are stand-ins: the service link
 * (svc/net.c) counts as Wi-Fi, and Wi-Fi is allowed. app_hold and
 * app_release do nothing because a native app is not unloaded while a
 * service runs. */
#include <string.h>
#include "system.h"
#include "net.h"
#include "nvs.h"
#include "tasks.h"
#include "../store.h"
#ifdef S3_WIFI
#include "../wifi/manager.h"
#endif
#if S3_VENDOR_ON
#include "../vendor/heap.h"
#endif
#include "board/keyboard.h"
#include "radio/radio.h"
#include "system/services.h"
#include "system/settings.h"

/* ---- Heap ------------------------------------------------------------------ */

/* weather.c holds its 672-byte reader and, while it waits for the link,
 * a wifi_facts_t of about 1.4 KiB. Smallest block first. */
static const size_t sizes[SVC_HEAP_BLOCKS] = {768, 1536};
static uint8_t small[768] __attribute__((aligned(8)));
static uint8_t large[1536] __attribute__((aligned(8)));
static uint8_t *const blocks[SVC_HEAP_BLOCKS] = {small, large};
static bool taken[SVC_HEAP_BLOCKS];
static unsigned failures;

void *malloc(size_t size)
{
    for (unsigned i = 0; i < SVC_HEAP_BLOCKS; ++i) {
        if (!taken[i] && size <= sizes[i]) {
            taken[i] = true;
            return blocks[i];
        }
    }
    ++failures;
    return NULL;
}

void free(void *p)
{
    for (unsigned i = 0; i < SVC_HEAP_BLOCKS; ++i)
        if (p == blocks[i])
            taken[i] = false;
#if S3_VENDOR_ON
    /* libpp frees its keys by this name, on CPU1, in the driver's own heap. */
    if (p && p != small && p != large)
        vk_free(p);
#endif
}

unsigned svc_heap_used(void)
{
    unsigned n = 0;
    for (unsigned i = 0; i < SVC_HEAP_BLOCKS; ++i)
        n += taken[i];
    return n;
}

unsigned svc_heap_failures(void)
{
    return failures;
}

/* ---- NVS on the native store ----------------------------------------------- */

/* A namespace is an id in the store's system space: "!" and its name. */
enum { SPACES = 2, ID = 16 };
static char spaces[SPACES][ID];

esp_err_t nvs_open_from_partition(const char *partition, const char *space, nvs_open_mode_t mode,
                                  nvs_handle_t *handle)
{
    (void)mode;
    size_t n = strnlen(space, ID);
    if (strcmp(partition, "settings") || !n || n > ID - 2)
        return ESP_FAIL;
    for (unsigned i = 0; i < SPACES; ++i) {
        if (spaces[i][0] && strcmp(spaces[i] + 1, space))
            continue;
        spaces[i][0] = '!';
        memcpy(spaces[i] + 1, space, n + 1);
        *handle = i + 1;
        return ESP_OK;
    }
    return ESP_FAIL;
}

static const char *space_of(nvs_handle_t handle)
{
    return handle >= 1 && handle <= SPACES && spaces[handle - 1][0] ? spaces[handle - 1] : NULL;
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *out, size_t *size)
{
    const char *space = space_of(handle);
    if (!space || !size)
        return ESP_FAIL;
    size_t stored = s3_app_load(space, key, NULL, 0);
    if (!stored || (out && stored > *size))
        return ESP_FAIL;
    if (out)
        s3_app_load(space, key, out, *size);
    *size = stored;
    return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *value, size_t size)
{
    const char *space = space_of(handle);
    return space && size && s3_app_save(space, key, value, size) ? ESP_OK : ESP_FAIL;
}

/* The runtime flushes the store when it is pending. */
esp_err_t nvs_commit(nvs_handle_t handle)
{
    return space_of(handle) ? ESP_OK : ESP_FAIL;
}

void nvs_close(nvs_handle_t handle)
{
    (void)handle;
}

/* ---- Waking the interface -------------------------------------------------- */

static bool woken;

void keyboard_wake(void)
{
    woken = true;
}

bool svc_woken(void)
{
    bool w = woken;
    woken = false;
    return w;
}

/* ---- Stand-ins ------------------------------------------------------------- */

#ifdef S3_WIFI
/* The manager's holds and facts, in the release's words. */
void wifi_hold(void)
{
    s3_wifi_hold();
}

void wifi_release(void)
{
    s3_wifi_release();
}

unsigned svc_wifi_holds(void)
{
    return s3_wifi_holds();
}

bool svc_wifi_failed(void)
{
    return s3_wifi_state() == LINK_FAILED;
}

/* The state only: no service reads the lists, and the shell has them. */
bool wifi_facts(wifi_facts_t *out)
{
    if (out->version == s3_wifi_version())
        return false;
    memset(out, 0, sizeof *out);
    out->version = s3_wifi_version();
    out->state = s3_wifi_state();
    if (out->state == RADIO_FAILED)
        /* Above RADIO_FULL are reasons that only the shell tells apart. */
        out->reason = s3_wifi_reason() + 1;
    out->joins = s3_wifi_joins();
    return true;
}

const settings_t *settings_current(void)
{
    static settings_t s;
    /* While the tasks are held there is no network, and the heap above may be
     * lent with their memory. weather.c takes a block of it before it starts
     * its task, so it has to hear this first. */
    s.wifi = s3_wifi_allowed() && !svc_tasks_held();
    return &s;
}
#else
static unsigned holds;
static uint32_t facts_version;
static bool facts_online;

void wifi_hold(void)
{
    ++holds;
}

void wifi_release(void)
{
    if (holds)
        --holds;
}

unsigned svc_wifi_holds(void)
{
    return holds;
}

bool svc_wifi_failed(void)
{
    return !svc_net_online();
}

/* Online while the service link has a default route, failed otherwise,
 * so a request without a link ends offline within about a second. */
bool wifi_facts(wifi_facts_t *out)
{
    bool online = svc_net_online();
    if (online != facts_online || !facts_version) {
        facts_online = online;
        ++facts_version;
    }
    if (out->version == facts_version)
        return false;
    memset(out, 0, sizeof *out);
    out->version = facts_version;
    out->state = online ? RADIO_ONLINE : RADIO_FAILED;
    return true;
}

const settings_t *settings_current(void)
{
    static const settings_t allowed = {.wifi = true};
    return &allowed;
}
#endif

void app_hold(void) {}
void app_release(void) {}
