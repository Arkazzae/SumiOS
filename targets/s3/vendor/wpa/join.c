#include "join.h"
#include "port.h"
#include "../kernel.h"
#include "esp_wifi.h"
#include <string.h>

/* libnet80211.a. ESP-IDF wraps both in functions that we do not have. */
esp_err_t esp_wifi_connect_internal(void);
esp_err_t esp_wifi_disconnect_internal(void);

vs_link_t vs_link;
static vk_events_t moved;
static bool leaving;
static uint32_t weak;           /* wpa_facts.weak before this try */

static void enter(unsigned state)
{
    vs_link.state = (uint8_t)state;
    if (state == VS_APART || state == VS_JOINED)
        vk_events_set(&moved, 1);
}

static unsigned explain(unsigned reason, bool was_joined)
{
    if (leaving)
        return VS_LEFT;
    if (was_joined)
        return reason == WIFI_REASON_BEACON_TIMEOUT ? VS_GONE : reason < 200 ? VS_SENT_AWAY : VS_NO_LUCK;
    if (wpa_facts.weak != weak)
        return VS_SECURITY;
    switch (reason) {
    case WIFI_REASON_NO_AP_FOUND:
        return VS_ABSENT;
    case WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
        return VS_SECURITY;
    case WIFI_REASON_AUTH_FAIL:         /* before SAE nobody has asked for the password */
        return vs_link.reached < VS_COMMIT ? VS_NO_LUCK : VS_PASSWORD;
    case WIFI_REASON_MIC_FAILURE:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
        return VS_PASSWORD;
    default:
        return VS_NO_LUCK;
    }
}

void vs_link_reached(unsigned step)
{
    if (step > vs_link.reached)
        vs_link.reached = (uint8_t)step;
}

void vs_link_heard(unsigned channel, int rssi)
{
    vs_link.channel = (uint8_t)channel;
    vs_link.rssi = (int8_t)(rssi < -127 ? -127 : rssi > -1 ? -1 : rssi);
}

void vs_link_state(const char *to, unsigned code)
{
    if (code >> 8)
        vs_link.code = (uint16_t)code;
    if (*to == 'r')
        vs_link_reached(VS_ADMITTED);
    else if (*to == 'a')
        vs_link_reached(to[1] == 's' ? VS_ASSOC : VS_AUTH);
}

void vs_link_event(int32_t id, const void *data, size_t size)
{
    if (id == WIFI_EVENT_STA_CONNECTED) {
        ++vs_link.joined;
        vs_link.wpa3 = wpa_by_sae();
        vs_link.only = wpa_only_sae();
        vs_link.why = vs_link.reason = 0;
        const wifi_event_sta_connected_t *e = data;
        if (size >= sizeof *e) {
            vs_link.channel = e->channel;
            memcpy(vs_link.bssid, e->bssid, sizeof vs_link.bssid);
        }
        vs_link_reached(VS_KEYED);
        enter(VS_JOINED);
    } else if (id == WIFI_EVENT_STA_DISCONNECTED && size >= sizeof(wifi_event_sta_disconnected_t)) {
        const wifi_event_sta_disconnected_t *e = data;
        ++vs_link.ended;
        vs_link.why = (uint8_t)explain(e->reason, vs_link.state == VS_JOINED);
        vs_link.reason = e->reason;
        if (e->rssi < 0 && e->rssi > -127)
            vs_link.rssi = e->rssi;
        leaving = false;
        enter(VS_APART);
    }
}

void vs_link_reset(void)
{
    memset(&vs_link, 0, sizeof vs_link);
    leaving = false;
}

static bool begin(void)
{
    vs_link.why = vs_link.reason = 0;
    vs_link.wpa3 = vs_link.only = false;
    vs_link.channel = vs_link.reached = 0;
    vs_link.rssi = 0;
    vs_link.code = vs_link.sae = 0;
    weak = wpa_facts.weak;
    vk_events_clear(&moved, 1);
    enter(VS_JOINING);              /* before the library's task can answer */
    vs_link.error = esp_wifi_connect_internal();
    if (vs_link.error != ESP_OK)
        vs_link.state = VS_APART;
    return vs_link.error == ESP_OK;
}

static bool usable(const char *password)
{
    size_t n = strnlen(password, 65);
    unsigned bad = n < 8 || n > 64;
    for (size_t i = 0; i < n && n <= 64; ++i) {
        char c = password[i];
        bad |= c < ' ' || c > '~';
        bad |= n == 64 && !((c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'f'));
    }
    return !bad;
}

bool vs_join(const uint8_t *name, size_t size, const char *password, unsigned least, unsigned channel)
{
    static const uint8_t threshold[] = {WIFI_AUTH_OPEN, WIFI_AUTH_WPA2_PSK, WIFI_AUTH_WPA3_PSK};
    vs_link.error = ESP_ERR_INVALID_ARG;
    if (vs_link.state != VS_APART || !size || size > sizeof ((wifi_config_t *)0)->sta.ssid || memchr(name, 0, size) ||
        !password || least > VS_WPA3 || (least == VS_OPEN ? *password != 0 : !usable(password)))
        return false;
    wifi_config_t config = {.sta = {
        .scan_method = channel ? WIFI_FAST_SCAN : WIFI_ALL_CHANNEL_SCAN,
        .channel = (uint8_t)channel,
        .sort_method = WIFI_CONNECT_AP_BY_SIGNAL,
        .threshold = {.rssi = -127, .authmode = threshold[least]},
        .pmf_cfg = {.capable = true},
        /* An access point that says it is WPA3 only now stays that. */
        .transition_disable = 1,
        /* No second set of elements for access points with "WPA3
         * compatible mode": the supplicant is built without it. */
        .disable_wpa3_compatible_mode = 1,
        .sae_pwe_h2e = WPA3_SAE_PWE_BOTH,
        .sae_pk_mode = WPA3_SAE_PK_MODE_DISABLED,
    }};
    wpa_least = (uint8_t)least;
    memcpy(config.sta.ssid, name, size);
    memcpy(config.sta.password, password, strnlen(password, sizeof config.sta.password));
    vs_link.error = esp_wifi_set_config(WIFI_IF_STA, &config);
    memset(&config, 0, sizeof config);
    __asm__ volatile ("" :: "r"(&config) : "memory");
    return vs_link.error == ESP_OK && begin();
}

bool vs_rejoin(void)
{
    return vs_link.state == VS_APART && begin();
}

bool vs_leave(void)
{
    if (vs_link.state != VS_JOINED && vs_link.state != VS_JOINING)
        return false;
    leaving = true;
    vk_events_clear(&moved, 1);
    enter(VS_LEAVING);
    vs_link.error = esp_wifi_disconnect_internal();
    if (vs_link.error != ESP_OK) {      /* it was over already, and no event comes */
        leaving = false;
        enter(VS_APART);
    }
    return vs_link.error == ESP_OK;
}

unsigned vs_settled(uint32_t ms)
{
    if (vs_link.state == VS_JOINING || vs_link.state == VS_LEAVING)
        vk_events_wait(&moved, 1, true, true, ms);
    return vs_link.state;
}
