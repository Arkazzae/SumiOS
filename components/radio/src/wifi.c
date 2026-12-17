/* The radio task, and Wi-Fi behind the state machine. */
#include <string.h>
#include <sys/time.h>

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "task.h"

#define FIRST_DAY 1767225600LL /* Before 1 January 2026 the clock has not been set. */
#define DAY       86400LL

/* The task used at most 1,716 bytes on the device, and writing a record from it adds under 2 KB. */
enum { STACK = 4096, PRIORITY = 4, CORE = 0, QUEUE = 8 };

const char RADIO_PARTITION[] = "settings";

static wifi_machine_t machine;
static QueueHandle_t queue;
static SemaphoreHandle_t lock;
static esp_netif_t *station;
static nvs_handle_t store;
static bool keep, sntp_on, has_network;
static void (*daily)(void), (*facts_changed)(void);

static void wipe(void *p, size_t size)
{
    volatile uint8_t *b = p;
    while (size--)
        *b++ = 0;
}

void radio_post(const radio_event_t *e)
{
    xQueueSend(queue, e, portMAX_DELAY);
}

void radio_lock(void)
{
    xSemaphoreTake(lock, portMAX_DELAY);
}

void radio_unlock(void)
{
    xSemaphoreGive(lock);
}

void radio_changed(void)
{
    if (facts_changed)
        facts_changed();
}

bool radio_room(size_t need)
{
    size_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    return heap_caps_get_free_size(caps) >= need + NEED_RESERVE &&
           heap_caps_get_largest_free_block(caps) >= NEED_RESERVE;
}

static void request(wifi_input_t type, int value)
{
    radio_post(&(radio_event_t){.type = (uint8_t)type, .value = (uint8_t)value});
}

/* Only these reasons say something about the password. Leaving on our own says nothing. */
static void dropped(const wifi_event_sta_disconnected_t *d)
{
    wifi_drop_t why = WIFI_DROP_OTHER;
    switch (d->reason) {
    case WIFI_REASON_ASSOC_LEAVE:
        return;
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_MIC_FAILURE:
        why = WIFI_DROP_PASSWORD;
        break;
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        why = WIFI_DROP_ABSENT;
        break;
    }
    request(WIFI_DROPPED, why);
}

static void heard(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == IP_EVENT) {
        request(WIFI_ADDRESSED, 0);
    } else if (id == WIFI_EVENT_SCAN_DONE) {
        request(WIFI_SEARCHED, 0);
    } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
        dropped(data);
    } else if (id == WIFI_EVENT_STA_CONNECTED) {
        const wifi_event_sta_connected_t *c = data;
        radio_event_t e = {.type = WIFI_ASSOCIATED, .network.channel = c->channel};
        memcpy(e.network.bssid, c->bssid, sizeof e.network.bssid);
        radio_post(&e);
    }
}

static void synced(struct timeval *now)
{
    radio_event_t e = {.type = WIFI_SYNCED, .utc = now->tv_sec};
    xQueueSend(queue, &e, 0);
}

/* What the drivers keep for good: the network stack, the event loop, the station's interface, and
 * the locks the driver makes the first time it is used, in the task that uses it. Made at the
 * start, they lie below the memory that apps take and leave it in one piece. The radio stays off.
 */
static bool network(void)
{
    esp_err_t loop = esp_event_loop_create_default();
    if (esp_netif_init() != ESP_OK || (loop != ESP_OK && loop != ESP_ERR_INVALID_STATE))
        return false;
    station = esp_netif_create_default_wifi_sta();
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    if (!station || esp_wifi_init(&config) != ESP_OK)
        return false;
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_deinit();
    return esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, heard, NULL) == ESP_OK &&
           esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, heard, NULL) == ESP_OK;
}

static bool start(void)
{
    if (!has_network || !radio_room(NEED_WIFI))
        return false;
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&config) != ESP_OK)
        return false;
    if (esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK &&
        esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK && esp_wifi_start() == ESP_OK) {
        /* What starts after the first frame, for the length of a trial. */
        ESP_LOGI("radio", "Wi-Fi started at %lld ms", esp_timer_get_time() / 1000);
        return true;
    }
    esp_wifi_deinit();
    return false;
}

static void stop(void)
{
    esp_wifi_stop();
    esp_wifi_deinit();
}

static bool connect(const wifi_network_t *n)
{
    wifi_config_t c = {
        .sta = {
            .scan_method = WIFI_ALL_CHANNEL_SCAN,
            .sort_method = WIFI_CONNECT_AP_BY_SIGNAL,
            .threshold.authmode = n->password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN,
            .sae_pwe_h2e = WPA3_SAE_PWE_BOTH,
            .channel = n->channel,
            .bssid_set = n->channel != 0,
        }};
    memcpy(c.sta.ssid, n->name.bytes, n->name.length);
    memcpy(c.sta.password, n->password, sizeof n->password);
    memcpy(c.sta.bssid, n->bssid, sizeof c.sta.bssid);
    bool ok = esp_wifi_set_config(WIFI_IF_STA, &c) == ESP_OK && esp_wifi_connect() == ESP_OK;
    wipe(&c, sizeof c);
    return ok;
}

/* What the search found, straight into the machine. Under the lock. */
static void found(void)
{
    wifi_ap_record_t ap;
    while (esp_wifi_scan_get_ap_record(&ap) == ESP_OK) {
        wifi_seen_t s = {
            .name.length = (uint8_t)strnlen((const char *)ap.ssid, RADIO_NAME_MAX),
            .rssi = ap.rssi,
            .channel = ap.primary,
            .locked = ap.authmode != WIFI_AUTH_OPEN && ap.authmode != WIFI_AUTH_OWE,
            .country = {ap.country.cc[0], ap.country.cc[1]},
        };
        memcpy(s.name.bytes, ap.ssid, s.name.length);
        memcpy(s.bssid, ap.bssid, sizeof s.bssid);
        wifi_machine_seen(&machine, &s);
    }
    esp_wifi_clear_ap_list();
}

/* Does what the machine said. Answers that come at once are returned, not queued, so that the task
 * never waits for its own queue. */
static int act(unsigned bits, uint8_t *answers)
{
    int n = 0;
    if (bits & WIFI_DO_STORE && keep) {
        nvs_set_blob(store, "known", &machine.known, sizeof machine.known);
        nvs_commit(store);
    }
    if (bits & WIFI_DO_STOP)
        stop();
    if (bits & WIFI_DO_START)
        answers[n++] = start() ? WIFI_STARTED : WIFI_NO_MEMORY;
    if (bits & WIFI_DO_DISCONNECT)
        esp_wifi_disconnect();
    if (bits & WIFI_DO_SEARCH && esp_wifi_scan_start(NULL, false) != ESP_OK)
        answers[n++] = WIFI_SEARCHED;
    if (bits & WIFI_DO_CONNECT && !connect(&machine.target))
        answers[n++] = WIFI_DROPPED;
    if (bits & WIFI_DO_SYNC) {
        esp_sntp_config_t c = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        c.wait_for_sync = false;
        c.sync_cb = synced;
        sntp_on = esp_netif_sntp_init(&c) == ESP_OK;
        if (!sntp_on)
            answers[n++] = WIFI_UNSYNCED;
    }
    if (bits & WIFI_DO_DAILY && daily)
        daily();
    return n;
}

static void step(const radio_event_t *e)
{
    radio_lock();
    uint32_t version = machine.version;
    if (e->type == WIFI_SEARCHED)
        found();
    unsigned bits = wifi_machine_step(&machine, e, esp_timer_get_time());
    bool changed = machine.version != version;
    radio_unlock();
    if (changed)
        radio_changed();
    if (sntp_on && !machine.syncing) {
        esp_netif_sntp_deinit();
        sntp_on = false;
    }
    if (e->type == WIFI_SYNCED)
        ESP_LOGI("radio", "clock set from the network at %lld ms", esp_timer_get_time() / 1000);
    if (e->type == WIFI_SYNCED && machine.synced == e->utc && keep) {
        nvs_set_i64(store, "synced", e->utc);
        nvs_commit(store);
    }
    uint8_t answers[8];
    int n = act(bits, answers);
    for (int i = 0; i < n; i++)
        step(&(radio_event_t){.type = answers[i]});
}

static void run(void *arg)
{
    has_network = network();
    for (;;) {
        int64_t now = esp_timer_get_time(), due = wifi_machine_due(&machine);
        TickType_t wait = due == INT64_MAX ? portMAX_DELAY
                          : due <= now     ? 0
                                           : (TickType_t)pdMS_TO_TICKS((due - now + 999) / 1000);
        radio_event_t e;
        if (!xQueueReceive(queue, &e, wait))
            e = (radio_event_t){.type = WIFI_TICK};
        if (e.type >= BT_HOLD)
            bt_handle(&e);
        else
            step(&e);
        wipe(&e, sizeof e);
    }
}

/* How long until the clock should be set again, from when it last was. */
static int64_t sync_in(int64_t synced)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    if (now.tv_sec < FIRST_DAY || now.tv_sec >= synced + DAY || now.tv_sec < synced)
        return 0;
    return (synced + DAY - now.tv_sec) * 1000000;
}

void radio_start(const radio_config_t *config)
{
    static StaticQueue_t queue_space;
    static uint8_t items[QUEUE * sizeof(radio_event_t)];
    static StaticSemaphore_t lock_space;
    static StaticTask_t task;
    static StackType_t stack[STACK];

    /* The drivers log the device's address and the network's at the info level. */
    static const char *const quiet[] = {"wifi",     "wifi_init",          "phy_init", "pp",
                                        "net80211", "esp_netif_handlers", "NimBLE",   "BLE_INIT"};
    for (size_t i = 0; i < sizeof quiet / sizeof *quiet; i++)
        esp_log_level_set(quiet[i], ESP_LOG_WARN);

    daily = config->daily;
    facts_changed = config->changed;
    keep = config->keep && nvs_flash_init_partition(RADIO_PARTITION) == ESP_OK &&
           nvs_open_from_partition(RADIO_PARTITION, "radio", NVS_READWRITE, &store) == ESP_OK;
    size_t size = sizeof machine.known;
    int64_t synced = 0;
    if (!keep || nvs_get_blob(store, "known", &machine.known, &size) != ESP_OK)
        size = 0;
    if (keep)
        nvs_get_i64(store, "synced", &synced);
    wifi_machine_start(&machine, size, config->wifi, synced, sync_in(synced), esp_timer_get_time());
    machine.automatic = config->clock;

    queue = xQueueCreateStatic(QUEUE, sizeof(radio_event_t), items, &queue_space);
    lock = xSemaphoreCreateMutexStatic(&lock_space);
    bt_begin(config->bluetooth, keep);
    xTaskCreateStaticPinnedToCore(run, "radio", STACK, NULL, PRIORITY, stack, &task, CORE);
}

void radio_awake(bool awake)
{
    request(WIFI_AWAKE, awake);
}

bool wifi_facts(wifi_facts_t *out)
{
    radio_lock();
    bool changed = out->version != machine.version;
    if (changed)
        wifi_machine_facts(&machine, out);
    radio_unlock();
    return changed;
}

void wifi_hold(void)
{
    request(WIFI_HOLD, 0);
}

void wifi_release(void)
{
    request(WIFI_RELEASE, 0);
}

void wifi_allow(bool allowed)
{
    request(WIFI_ALLOW, allowed);
}

void wifi_search(void)
{
    request(WIFI_SEARCH, 0);
}

void wifi_join(const radio_name_t *name, char *password)
{
    radio_event_t e = {.type = WIFI_JOIN};
    e.network.name.length = name->length < RADIO_NAME_MAX ? name->length : RADIO_NAME_MAX;
    memcpy(e.network.name.bytes, name->bytes, e.network.name.length);
    size_t length = strnlen(password, WIFI_PASSWORD_MAX + 1);
    if (length <= WIFI_PASSWORD_MAX)
        memcpy(e.network.password, password, length);
    else
        e.type = WIFI_TICK; /* Too long to be a password: join nothing. */
    wipe(password, length);
    radio_post(&e);
    wipe(&e, sizeof e);
}

static void named(wifi_input_t type, const radio_name_t *name)
{
    radio_event_t e = {.type = (uint8_t)type};
    e.network.name.length = name->length < RADIO_NAME_MAX ? name->length : RADIO_NAME_MAX;
    memcpy(e.network.name.bytes, name->bytes, e.network.name.length);
    radio_post(&e);
}

void wifi_connect(const radio_name_t *known)
{
    named(WIFI_CONNECT, known);
}

void wifi_forget(const radio_name_t *known)
{
    named(WIFI_FORGET, known);
}

void wifi_stop_joining(void)
{
    request(WIFI_STOP_JOINING, 0);
}

void wifi_sync(void)
{
    request(WIFI_SYNC, 0);
}

void wifi_clock(bool automatic)
{
    request(WIFI_CLOCK, automatic);
}
