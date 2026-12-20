/* The portal's switch and its own task: the memory it takes, Wi-Fi, the sessions in NVS and the
 * facts for the screen.
 *
 * Turning it on happens in the screen task on the Settings screen, where no app is open: the block,
 * the server and this task are taken there and then, before anything else can split the memory. The
 * task then waits for Wi-Fi, watches it, and turns the portal off by itself when it goes. Turning
 * it off, from Settings or by itself, happens in this task, which gives everything back and ends. */
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>

#include "device.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "nvs.h"
#include "portal/json.h"
#include "portal/mdns_device.h"
#include "psa/crypto.h"
#ifdef SUMIOS_USB_PORTAL
#include "portal/transport.h"
#endif

/* The name it holds on the network, such as sumi.local, or empty while it probes or has none. */
void portal_host_name(char out[PORTAL_HOST_MAX + 1])
{
    out[0] = 0;
    char name[PORTAL_MDNS_NAME_MAX + 1];
    portal_mdns_name(name);
    /* sumi-9.local is the longest name it takes; a longer one is not shown at all. */
    if (strlen(name) <= PORTAL_HOST_MAX)
        memcpy(out, name, strlen(name) + 1);
}

#define FIRST_DAY   1767225600LL /* Before 1 January 2026 the clock has not been set. */
#define CHECK_US    (250 * 1000LL)
#define JOIN_US     (30 * 1000 * 1000LL) /* Wi-Fi has this long to come online. */
#define AWAY_US     (15 * 1000 * 1000LL) /* and this long to come back when it went. */

enum {
    STACK = 3072,
    PRIORITY = 3, /* Below the radio task (4), the stream of a list (5) and sound (6). */
    CORE = 0,
    /* What starting needs besides the block: the server's task and sockets, this task, and room for
     * requests. radio_room adds the reserve every radio leaves. */
    NEED = sizeof(block_t) + 6144 + STACK + 8 * 1024,
#ifdef SUMIOS_USB_PORTAL
    USB_STACK = 4096,
    /* The NCM task, up to five queued Ethernet frames and lwIP receive buffers. */
    USB_NEED = NEED + (USB_STACK - STACK) + 17 * 1024,
#endif
};

static const char TAG[] = "portal", NVS_PART[] = "settings", SPACE[] = "portal", KEY[] = "sessions";

block_t *portal_block;
portal_port_t portal_port;

static TaskHandle_t task;
static atomic_bool stop_asked;
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static portal_facts_t facts;
/* The code the screen shows, under `lock`. A pairing draws the next one in the server's task while
 * another task copies the facts; hashing cannot run in a critical section, so the server copies the
 * new code here under the lock instead of drawing it there. */
static char code[sizeof facts.code];
static atomic_bool hash_broke;

#ifdef SUMIOS_USB_PORTAL
/* Fixed before the server starts, unchanged until its sockets are closed. */
static bool via_usb, usb_cleanup;

bool portal_stopping(void)
{
    return atomic_load(&stop_asked);
}

bool portal_over_usb(void)
{
    return via_usb;
}
#endif

/* What the screen told, under `lock`. */
static struct {
    const char *version;
    char language[3];
    int16_t zone;
    uint8_t battery, bars;
    bool online, app;
    uint8_t wifi_size;
    uint8_t wifi[RADIO_NAME_MAX];
    char app_id[16];
    char app_name[48];
} told = {.version = "", .language = "en"};

void portal_lock(void)
{
    portENTER_CRITICAL(&lock);
}

void portal_unlock(void)
{
    portEXIT_CRITICAL(&lock);
}

/* --- Facts --- */

static void set_facts(uint8_t state, uint8_t why, uint32_t address)
{
    portENTER_CRITICAL(&lock);
    facts.state = state;
    facts.why = why;
    facts.address = address;
    facts.https = state == PORTAL_ON && portal_block && portal_block->https;
#ifdef SUMIOS_USB_PORTAL
    facts.usb = state != PORTAL_OFF && via_usb;
#endif
    if (state == PORTAL_ON)
        memcpy(facts.code, code, sizeof facts.code);
    else
        facts.code[0] = 0;
    if (state != PORTAL_ON)
        facts.host[0] = 0; /* The name comes with host_changed once it is held. */
    facts.version++;
    portEXIT_CRITICAL(&lock);
    if (portal_port.wake)
        portal_port.wake();
}

void portal_code_changed(void)
{
    portENTER_CRITICAL(&lock);
    memcpy(code, portal_block->auth.code, sizeof code);
    if (facts.state == PORTAL_ON) {
        memcpy(facts.code, code, sizeof facts.code);
        facts.version++;
    }
    portEXIT_CRITICAL(&lock);
    portal_port.wake();
}

/* The name it holds, which Settings shows under the address, once probing has won it. */
static void host_changed(void)
{
    char host[PORTAL_HOST_MAX + 1];
    portal_host_name(host);
    portENTER_CRITICAL(&lock);
    bool changed = facts.state == PORTAL_ON && strcmp(host, facts.host);
    if (changed) {
        memcpy(facts.host, host, sizeof host);
        facts.version++;
    }
    portEXIT_CRITICAL(&lock);
    if (changed)
        portal_port.wake();
}

bool portal_facts(portal_facts_t *out)
{
    portENTER_CRITICAL(&lock);
    bool changed = out->version != facts.version;
    if (changed)
        *out = facts;
    portEXIT_CRITICAL(&lock);
    return changed;
}

void portal_tell(const portal_status_t *s)
{
    portENTER_CRITICAL(&lock);
    told.version = s->version;
    snprintf(told.language, sizeof told.language, "%s", s->language);
    told.zone = s->zone;
    told.battery = s->battery;
    told.online = s->online;
    told.bars = s->bars;
    told.wifi_size = s->wifi_size < sizeof told.wifi ? s->wifi_size : sizeof told.wifi;
    memcpy(told.wifi, s->wifi, told.wifi_size);
    told.app = s->app_id != NULL;
    snprintf(told.app_id, sizeof told.app_id, "%s", s->app_id ? s->app_id : "");
    snprintf(told.app_name, sizeof told.app_name, "%s", s->app_name ? s->app_name : "");
    portEXIT_CRITICAL(&lock);
}

void portal_language(char out[3])
{
    portENTER_CRITICAL(&lock);
    memcpy(out, told.language, 3);
    portEXIT_CRITICAL(&lock);
}

const char *portal_version(void)
{
    return told.version; /* A string of the firmware that never changes. */
}

size_t portal_status_json(char *out, size_t size)
{
    /* Copied first: the writer is too slow for a critical section. */
    portENTER_CRITICAL(&lock);
    __typeof__(told) t = told;
    portEXIT_CRITICAL(&lock);
    portal_json_t w;
    portal_json_start(&w, out, size);
    portal_json_object(&w);
    portal_json_key(&w, "version");
    portal_json_string(&w, t.version);
    portal_json_key(&w, "language");
    portal_json_string(&w, t.language);
    portal_json_key(&w, "time");
    portal_json_int(&w, portal_utc());
    portal_json_key(&w, "zone");
    portal_json_int(&w, t.zone);
    portal_json_key(&w, "battery");
    portal_json_object(&w);
    portal_json_key(&w, "percent");
    portal_json_int(&w, t.battery);
    /* The board cannot tell whether it charges. */
    portal_json_key(&w, "charging");
    portal_json_bool(&w, false);
    portal_json_close(&w);
#ifdef SUMIOS_USB_PORTAL
    if (portal_over_usb()) {
        portal_json_key(&w, "usb");
        portal_json_bool(&w, true);
    }
#endif
    portal_json_key(&w, "wifi");
    if (t.online) {
        portal_json_object(&w);
        portal_json_key(&w, "name");
        portal_json_bytes(&w, t.wifi, t.wifi_size);
        portal_json_key(&w, "bars");
        portal_json_int(&w, t.bars);
        portal_json_close(&w);
    } else {
        portal_json_null(&w);
    }
    portal_json_key(&w, "app");
    if (t.app) {
        portal_json_object(&w);
        portal_json_key(&w, "id");
        portal_json_string(&w, t.app_id);
        portal_json_key(&w, "name");
        portal_json_string(&w, t.app_name);
        portal_json_close(&w);
    } else {
        portal_json_null(&w);
    }
    portal_json_key(&w, "dev");
    portal_json_bool(&w, false);
    portal_json_close(&w);
    return portal_json_end(&w);
}

/* --- Time --- */

int64_t portal_utc(void)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    return now.tv_sec < FIRST_DAY ? 0 : (int64_t)now.tv_sec;
}

uint16_t portal_day(void)
{
    return (uint16_t)(portal_utc() / 86400);
}

uint32_t portal_seconds(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000000);
}

/* --- Sessions in NVS --- */

static void io_random(void *context, void *out, size_t size)
{
    (void)context;
    esp_fill_random(out, size);
}

static void io_sha256(void *context, const void *data, size_t size, uint8_t digest[32])
{
    (void)context;
    size_t length = 0;
    if (psa_hash_compute(PSA_ALG_SHA_256, data, size, digest, 32, &length) == PSA_SUCCESS &&
        length == 32)
        return;
    memset(digest, 0, 32);
    atomic_store(&hash_broke, true);
    ESP_LOGE(TAG, "a hash failed");
}

bool portal_hash_failed(void)
{
    return atomic_exchange(&hash_broke, false);
}

static const portal_io_t io = {NULL, io_random, io_sha256};

/* Only when they changed: an erase of NVS stops flash, and with it the music, for a moment. */
void portal_store(void)
{
    block_t *b = portal_block;
    if (!b || !b->auth.changed)
        return;
    portal_auth_save(&b->auth, b->blob);
    nvs_handle_t store;
    if (nvs_open_from_partition(NVS_PART, SPACE, NVS_READWRITE, &store) != ESP_OK)
        return;
    if (nvs_set_blob(store, b->https ? "tls_sessions" : KEY, b->blob, sizeof b->blob) != ESP_OK || nvs_commit(store) != ESP_OK)
        ESP_LOGW(TAG, "the sessions were not stored");
    nvs_close(store);
}

static void load(block_t *b)
{
    portal_auth_start(&b->auth, &io);
    nvs_handle_t store;
    if (nvs_open_from_partition(NVS_PART, SPACE, NVS_READONLY, &store) != ESP_OK)
        return; /* Nothing stored yet. */
    size_t size = sizeof b->blob;
    esp_err_t err = nvs_get_blob(store, b->https ? "tls_sessions" : KEY, b->blob, &size);
    nvs_close(store);
    if (err == ESP_ERR_NVS_NOT_FOUND)
        return;
    if (err == ESP_OK && portal_auth_load(&b->auth, b->blob, size))
        return;
    /* A blob of another version or a damaged one: a fresh one replaces it. */
    ESP_LOGW(TAG, "the stored sessions were unreadable and are replaced");
    b->auth.changed = true;
    portal_store();
}

/* --- Wi-Fi --- */

uint32_t portal_address_now(void)
{
#ifdef SUMIOS_USB_PORTAL
    if (via_usb)
        return portal_usb_ready() ? portal_usb_address() : 0;
#endif
    esp_netif_ip_info_t info;
    esp_netif_t *station = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!station || esp_netif_get_ip_info(station, &info) != ESP_OK)
        return 0;
    return ntohl(info.ip.addr);
}

static void heap(const char *when)
{
    ESP_LOGI(TAG, "%s: heap %u free, largest block %u", when,
             heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
}

/* Gives back everything the start took, in the reverse order. `why` < 0: turned off by hand. */
static void stop(int why)
{
    portal_mdns_stop(); /* Does nothing when the responder never started. */
    watch_going();
    http_stop();
    if (portal_port.service_tick) portal_port.service_tick(true);
    watch_stop();
    portal_port.card_hold(false);
#ifdef SUMIOS_USB_PORTAL
    if (via_usb) {
        /* Do not remove the netif until both socket owners have stopped. */
        usb_cleanup = !portal_usb_stop();
        if (usb_cleanup)
            why = PORTAL_NOT_STARTED;
    } else
#endif
        wifi_release();
    portal_store();
    block_t *b = portal_block;
    portal_block = NULL;
    heap_caps_free(b);
    set_facts(why < 0 ? PORTAL_OFF : PORTAL_FAILED, why < 0 ? 0 : (uint8_t)why, 0);
    portal_port.vpn_hold(false);
    heap("portal stopped");
}

static int failure(uint8_t reason)
{
    return reason == RADIO_NOT_ALLOWED ? PORTAL_WIFI_OFF
           : reason == RADIO_NO_MEMORY ? PORTAL_NO_MEMORY
                                       : PORTAL_NO_WIFI;
}

static void run(void *unused)
{
    (void)unused;
    int64_t started = esp_timer_get_time(), away = 0, checked = 0;
    uint32_t address = 0;
    int why = -1;
    while (!atomic_load(&stop_asked)) {
        int due = watch_due();
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(due < 0 || due > 250 ? 250 : due));
        if (atomic_load(&stop_asked))
            break;
        watch_tick();
        if (portal_port.service_tick) portal_port.service_tick(false);
        int64_t now = esp_timer_get_time();
        if (now - checked < CHECK_US)
            continue;
        checked = now;
        wifi_facts(&portal_block->wifi);
        uint8_t state = portal_block->wifi.state;
        uint32_t a = state == RADIO_ONLINE ? portal_address_now() : 0;
        if (a) {
            away = 0;
            if (a != address) {
                /* Without the responder the portal still works at its address. */
                if (address)
                    portal_mdns_address(a);
                else if (!portal_mdns_start(a))
                    ESP_LOGW(TAG, "no mDNS: only the address works");
                address = a;
                set_facts(PORTAL_ON, 0, a);
                ESP_LOGI(TAG, "on at %s://%u.%u.%u.%u", portal_block->https ? "https" : "http", (unsigned)(a >> 24),
                         (unsigned)(a >> 16 & 255), (unsigned)(a >> 8 & 255),
                         (unsigned)(a & 255));
            }
            host_changed();
            continue;
        }
        if (state == RADIO_FAILED) {
            why = failure(portal_block->wifi.reason);
            break;
        }
        /* Still joining, or joining again after the network went for a moment. */
        if (!away)
            away = now;
        if ((!address && now - started > JOIN_US) || (address && now - away > AWAY_US)) {
            why = PORTAL_NO_WIFI;
            break;
        }
    }
    ESP_LOGI(TAG, "stopping%s", why < 0 ? "" : ": Wi-Fi went");
    stop(why);
    task = NULL;
    vTaskDelete(NULL);
}

#ifdef SUMIOS_USB_PORTAL
/* No Wi-Fi hold or radio request on this path. The local server comes up only
 * after the host has opened the Ethernet link. A disconnect ends the session. */
static void run_usb(void *unused)
{
    (void)unused;
    int why = -1;
    int64_t started = esp_timer_get_time(), checked = 0;
    if (!atomic_load(&stop_asked) && !portal_usb_start())
        why = PORTAL_NOT_STARTED;
    while (why < 0 && !atomic_load(&stop_asked)) {
        int64_t now = esp_timer_get_time();
        if (!portal_usb_ready()) {
            if (portal_server || now - started >= JOIN_US) {
                why = PORTAL_USB_DISCONNECTED;
                break;
            }
        } else {
            if (!portal_server) {
                uint32_t address = portal_usb_address();
                if (!address || !http_start()) {
                    why = PORTAL_NOT_STARTED;
                    break;
                }
                if (!portal_mdns_start(address))
                    ESP_LOGW(TAG, "no USB mDNS: only the address works");
                set_facts(PORTAL_ON, 0, address);
            }
            if (now - checked >= CHECK_US) {
                checked = now;
                host_changed();
            }
            watch_tick();
            if (portal_port.service_tick) portal_port.service_tick(false);
        }
        int due = portal_server ? watch_due() : -1;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(due < 0 || due > 250 ? 250 : due));
    }
    atomic_store(&stop_asked, true);
    stop(why);
    task = NULL;
    vTaskDelete(NULL);
}
#endif

void portal_poke(void)
{
    TaskHandle_t t = task;
    if (t)
        xTaskNotifyGive(t);
}

/* --- The switch --- */

void portal_init(const portal_port_t *port)
{
    portal_port = *port;
}

#ifdef SUMIOS_USB_PORTAL
static void switch_portal(bool on, bool usb)
#else
void portal_switch(bool on)
#endif
{
    if (!on) {
        if (task) {
            atomic_store(&stop_asked, true);
            xTaskNotifyGive(task);
        } else if (facts.state == PORTAL_FAILED) {
            set_facts(PORTAL_OFF, 0, 0); /* The reason has been read. */
        }
        return;
    }
    if (task)
        return; /* On, or still stopping. */
#ifdef SUMIOS_USB_PORTAL
    via_usb = usb;
    /* A failed teardown must never leave a USB interface beside a Wi-Fi listener. */
    if (usb_cleanup && !portal_usb_stop()) {
        set_facts(PORTAL_FAILED, PORTAL_NOT_STARTED, 0);
        return;
    }
    usb_cleanup = false;
#endif
    if (!portal_port.vpn_hold(true)) {
        set_facts(PORTAL_FAILED, PORTAL_NOT_STARTED, 0);
        return;
    }
    heap("portal starting");
    size_t need = NEED;
#ifdef SUMIOS_USB_PORTAL
    if (usb)
        need = USB_NEED;
#endif
    if (!radio_room(need) ||
        !(portal_block = heap_caps_calloc(1, sizeof *portal_block,
                                          MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA))) {
        portal_port.vpn_hold(false);
        ESP_LOGW(TAG, "not enough memory to start");
        set_facts(PORTAL_FAILED, PORTAL_NO_MEMORY, 0);
        return;
    }
    /* Never accept a session issued over HTTP on the encrypted listener. */
    char *probe = (char *)portal_block->work;
    portal_block->https = portal_port.credential && portal_port.credential("portal.crt", probe, WORK_SIZE) != -1;
#ifdef SUMIOS_USB_PORTAL
    if (usb) portal_block->https = false;
#endif
    load(portal_block);
    memcpy(code, portal_block->auth.code, sizeof code); /* No other task reads it yet. */
    watch_start();
    atomic_store(&stop_asked, false);
#ifdef SUMIOS_USB_PORTAL
    if (usb) {
        portal_port.card_hold(true);
        set_facts(PORTAL_STARTING, 0, 0);
        if (xTaskCreatePinnedToCore(run_usb, "portal", USB_STACK, NULL, PRIORITY, &task, CORE) !=
            pdPASS) {
            task = NULL;
            stop(PORTAL_NOT_STARTED);
        }
        return;
    }
#endif
    if (!http_start() ||
        xTaskCreatePinnedToCore(run, "portal", STACK, NULL, PRIORITY, &task, CORE) != pdPASS) {
        ESP_LOGW(TAG, "the server did not start");
        http_stop();
        task = NULL;
        heap_caps_free(portal_block);
        portal_block = NULL;
        portal_port.vpn_hold(false);
        set_facts(PORTAL_FAILED, PORTAL_NOT_STARTED, 0);
        return;
    }
    portal_port.card_hold(true);
    wifi_hold();
    set_facts(PORTAL_STARTING, 0, 0);
    heap("portal started");
}

#ifdef SUMIOS_USB_PORTAL
void portal_switch(bool on)
{
    switch_portal(on, false);
}

void portal_switch_usb(bool on)
{
    switch_portal(on, true);
}
#endif
