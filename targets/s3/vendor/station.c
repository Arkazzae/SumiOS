#include "station.h"
#include "heap.h"
#include "kernel.h"
#include "osi.h"
#include "power.h"
#include "radio.h"
#ifdef S3_VENDOR_JOIN
#include "wpa/join.h"
#include "wpa/port.h"
#endif
#include <string.h>

/* libnet80211.a */
int esp_wifi_init_internal(const wa_init_t *config);
int esp_wifi_deinit_internal(void);
int esp_wifi_register_wpa_cb_internal(wa_hooks_t *hooks);
int esp_wifi_unregister_wpa_cb_internal(void);
int esp_wifi_set_storage(int where);
int esp_wifi_set_mode(int mode);
int esp_wifi_set_country(const wa_country_t *country);
int esp_wifi_set_ps(int saving);
int esp_wifi_set_max_tx_power(int8_t quarters);
int esp_wifi_get_max_tx_power(int8_t *quarters);
int esp_wifi_internal_set_log_level(int level);
int esp_wifi_start(void);
int esp_wifi_stop(void);
int esp_wifi_scan_start(const wa_scan_t *what, bool wait);
int esp_wifi_scan_stop(void);
int esp_wifi_scan_get_ap_record(wa_ap_t *ap);
int esp_wifi_clear_ap_list(void);

vs_facts_t vs_facts;
void (*vs_told)(void);
static vk_events_t came;
static bool begun, started;            /* the library: it has to be put away again */

static bool step(int which, int error)
{
    vs_facts.step = (uint8_t)which;
    vs_facts.error = error;
    return error == WA_OK;
}

#ifndef S3_VENDOR_JOIN
/* Scanning needs none of it: the keys of a connection do. */
static int no_crypto(void)
{
    ++vs_facts.crypto;
    return -1;
}

static void *no_frame(void)
{
    ++vs_facts.crypto;
    return NULL;
}

static bool yes(void) { return true; }
#endif

static void heard(int32_t id, const void *data, size_t size)
{
    (void)data;
    (void)size;
#ifdef S3_VENDOR_JOIN
    vs_link_event(id, data, size);
#endif
    if (id >= 0 && id < 32)
        vk_events_set(&came, 1u << id);
    if (vs_told)
        vs_told();
}

static bool wait(int32_t id, uint32_t ms)
{
    return vk_events_wait(&came, 1u << id, true, true, ms) >> id & 1;
}

/* The numbers of ESP-IDF's smallest set that still joins and downloads. Its
 * header says what each of them is. */
static int init(void)
{
    wa_init_t config = {
        .osi = &vo_osi,
        .static_rx = 3, .dynamic_rx = 6,
        .tx_type = 1, .dynamic_tx = 6,
        .mgmt_rx = 5,
        .ampdu_rx = 1, .ampdu_tx = 1, .rx_ba_window = 6,
        .nano = 1,
        .beacon_most = 752, .mgmt_short = 32,
        .hetb_queues = 1,
        .stack = 6144,
        .magic = WA_INIT_MAGIC,
    };
#ifdef S3_VENDOR_JOIN
    /* Without the flag the library leaves the hooks for WPA3 alone. */
    config.features = WA_FEATURE_WPA3;
    memcpy(config.crypto, &wpa_crypto, sizeof config.crypto);
#else
    config.crypto[0] = sizeof config.crypto;
    config.crypto[1] = 1;               /* ESP_WIFI_CRYPTO_VERSION */
    for (unsigned i = 2; i < 13; ++i)   /* CCMP's two return a frame */
        config.crypto[i] = i == 7 || i == 8 ? (uint32_t)(uintptr_t)no_frame : (uint32_t)(uintptr_t)no_crypto;
#endif
    return esp_wifi_init_internal(&config);
}

/* The supplicant puts its own hooks in. */
static int hook(void)
{
#ifdef S3_VENDOR_JOIN
    vs_link_reset();
    vo_on_state(vs_link_state);
    esp_wifi_internal_set_log_level(3);     /* ESP_LOG_INFO: it says nothing by itself */
    return wpa_begin();
#else
    wa_hooks_t *hooks = vk_calloc(1, sizeof *hooks);
    if (!hooks)
        return WA_NO_MEMORY;
    hooks->sta_start = hooks->sta_stop = yes;
    return esp_wifi_register_wpa_cb_internal(hooks);
#endif
}

/* Not on the air with more than power.h allows, whatever the library makes of
 * the number. */
static int limit(void)
{
    int8_t now = 0;
    int error = esp_wifi_set_max_tx_power(4 * VENDOR_DBM);
    if (error == WA_OK)
        error = esp_wifi_get_max_tx_power(&now);
    vs_facts.power = now;
    return error == WA_OK && now > 4 * VENDOR_DBM ? WA_FAIL : error;
}

bool vs_start(void)
{
    static const wa_country_t everywhere = {.code = "01", .first = 1, .n = VS_CHANNELS, .most_dbm = VENDOR_DBM, .manual = 1};
    came.bits = 0;
    vo_on_event(heard);
    step(VS_SUPPLY, WA_OK);
    vr_supply(true);
    begun = true;
    if (!step(VS_INIT, init()) || !step(VS_HOOKS, hook()) || !step(VS_STORAGE, esp_wifi_set_storage(WA_STORAGE_RAM)) ||
        !step(VS_MODE, esp_wifi_set_mode(WA_MODE_STA)) || !step(VS_COUNTRY, esp_wifi_set_country(&everywhere)))
        return false;
    started = true;
    vs_facts.step = VS_START;           /* The PHY calibrates in here. */
    if (!step(VS_START, esp_wifi_start()) || !step(VS_POWER, limit()) || !step(VS_AWAKE, esp_wifi_set_ps(0)))
        return false;
    return step(VS_ON, wait(WA_EVENT_STA_START, 1000) ? WA_OK : WA_FAIL);
}

bool vs_look(uint32_t ms, bool ask)
{
    vk_events_clear(&came, 1u << WA_EVENT_SCAN_DONE);
    const wa_scan_t what = {
        .show_hidden = true,
        .type = ask ? WA_SCAN_ACTIVE : WA_SCAN_PASSIVE,
        .time = {.active_min = ms, .active_max = ms, .passive = ms},
        .most = VS_MOST,
    };
    return step(VS_SCAN, esp_wifi_scan_start(&what, false));
}

bool vs_looked(void) { return came.bits >> WA_EVENT_SCAN_DONE & 1; }

/* One at a time: the library frees each as it hands it over. */
bool vs_next(wa_ap_t *ap)
{
    if (esp_wifi_scan_get_ap_record(ap) == WA_OK)
        return true;
    memset(ap, 0, sizeof *ap);
    __asm__ volatile ("" :: "r"(ap) : "memory");
    return false;
}

void vs_look_stop(void)
{
    if (!vs_looked())
        esp_wifi_scan_stop();
    esp_wifi_clear_ap_list();
}

bool vs_scan(uint32_t ms, vs_scan_t *out)
{
    memset(out, 0, sizeof *out);
    if (!vs_look(ms, false) ||
        !step(VS_WAIT, wait(WA_EVENT_SCAN_DONE, (ms + 100) * 14 + 1000) ? WA_OK : WA_FAIL))
        return false;
    vs_facts.step = VS_LIST;
    wa_ap_t ap;
    while (vs_next(&ap)) {
        unsigned c = ap.channel <= VS_CHANNELS ? ap.channel : 0;
        if (!out->found[c]++ || ap.rssi > out->best[c])
            out->best[c] = ap.rssi;
        ++out->total;
    }
    esp_wifi_clear_ap_list();
    vs_facts.step = VS_ON;
    return true;
}

bool vs_stop(void)
{
    bool ok = true;
    if (started) {
        ok = step(VS_STOP, esp_wifi_stop());
        if (ok)
            ok = step(VS_STOP, wait(WA_EVENT_STA_STOP, 1000) ? WA_OK : WA_FAIL);
    }
    if (begun) {
#ifdef S3_VENDOR_JOIN
        wpa_end();
#else
        esp_wifi_unregister_wpa_cb_internal();
#endif
        ok = step(VS_DEINIT, esp_wifi_deinit_internal()) && ok;
        vr_supply(false);
    }
    begun = started = false;
    if (ok)
        vs_facts.step = VS_OFF;
    return ok;
}
