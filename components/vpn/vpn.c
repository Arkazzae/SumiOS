/* One owner for the lifetime of a node. No SDK call waits for a network operation. */
#include "wg.h"
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "microlink_internal.h"
#include "nvs.h"
#include "radio/radio.h"

#if defined(CONFIG_ESP_COREDUMP_ENABLE) || !defined(CONFIG_ML_PACKET_FILTER_ENFORCE) || !defined(CONFIG_ML_DERP_VERIFY_CERT) || \
    defined(CONFIG_ML_ENABLE_CONFIG_HTTPD) || defined(CONFIG_ML_SUBNET_ROUTER) || \
    defined(CONFIG_ML_OTA_ROLLBACK) || \
    (defined(CONFIG_ML_CTRL_TLS) && !defined(CONFIG_ML_CTRL_TLS_VERIFY_CERT))
#error "Unsafe MicroLink configuration"
#endif

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static vpn_status_t current = {.state = VPN_OFF};
static bool busy, portal, stop, forget;
static vpn_mode_t selected;

vpn_mode_t vpn_mode(void)
{
    portENTER_CRITICAL(&lock);
    vpn_mode_t mode = selected;
    portEXIT_CRITICAL(&lock);
    return mode;
}

void vpn_publish(const vpn_status_t *status)
{
    portENTER_CRITICAL(&lock);
    if (!stop)
        current = *status;
    portEXIT_CRITICAL(&lock);
}

void vpn_wipe(void *data, size_t size)
{
    volatile unsigned char *p = data;
    while (size--)
        *p++ = 0;
}

bool vpn_busy(void)
{
    portENTER_CRITICAL(&lock);
    bool active = busy;
    portEXIT_CRITICAL(&lock);
    return active;
}

bool vpn_portal_hold(bool hold)
{
    portENTER_CRITICAL(&lock);
    bool ok = !hold || !busy;
    if (ok)
        portal = hold;
    portEXIT_CRITICAL(&lock);
    return ok;
}

void vpn_status(vpn_status_t *out)
{
    portENTER_CRITICAL(&lock);
    *out = portal ? (vpn_status_t){.state = VPN_PORTAL} : current;
    portEXIT_CRITICAL(&lock);
}

bool vpn_stopping(void)
{
    portENTER_CRITICAL(&lock);
    bool requested = stop;
    portEXIT_CRITICAL(&lock);
    return requested;
}

/* The upstream reset assumes the default NVS partition and ignores write failures. */
static bool erase_identity(void)
{
    static const char *const names[] = {"microlink", "ml_peers", "ml_config"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(*names); ++i) {
        nvs_handle_t h;
        if (nvs_open_from_partition("settings", names[i], NVS_READWRITE, &h) != ESP_OK)
            return false;
        bool ok = nvs_erase_all(h) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
        if (!ok)
            return false;
    }
    return true;
}

bool vpn_online(void)
{
    wifi_facts_t facts = {0};
    wifi_facts(&facts);
    return facts.state == RADIO_ONLINE;
}

static vpn_state_t watch(microlink_t *ml)
{
    unsigned waiting = 0;
    while (!vpn_stopping()) {
        if (!vpn_online())
            return VPN_NO_WIFI;
        vpn_status_t next = {.state = VPN_STARTING};
        switch (microlink_get_state(ml)) {
        case ML_STATE_NEEDS_LOGIN:
            if (microlink_get_auth_url(ml, next.login_url, sizeof(next.login_url)) == ESP_OK) {
                static const char prefix[] = "https://login.tailscale.com/";
                if (strncmp(next.login_url, prefix, sizeof(prefix) - 1))
                    return VPN_AUTH_FAILED;
                next.state = VPN_LOGIN;
            }
            break;
        case ML_STATE_CONNECTED: {
            /* Registration alone can succeed even if allocating the interface failed. */
            uint32_t ip = microlink_get_vpn_ip(ml);
            if ((xEventGroupGetBits(ml->events) & ML_EVT_WG_READY) && ip) {
                microlink_ip_to_str(ip, next.ip);
                next.peers = microlink_get_peer_count(ml);
                next.state = VPN_CONNECTED;
            }
            break;
        }
        case ML_STATE_AUTH_FAILED: return VPN_AUTH_FAILED;
        case ML_STATE_ERROR: return VPN_ERROR;
        default: break;
        }
        if (next.state == VPN_CONNECTED)
            waiting = 0;
        else if (++waiting >= 1500) /* Five minutes including interactive login. */
            return VPN_ERROR;
        vpn_publish(&next);
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    return VPN_OFF;
}

static vpn_state_t session(wg_config_t *wg)
{
    for (unsigned i = 0; !vpn_online(); ++i) {
        if (vpn_stopping())
            return VPN_OFF;
        if (i >= 150)
            return VPN_NO_WIFI;
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    /* An HTTPS job begun before Connect may still be releasing its buffers.
     * Keep the 16 KiB radio reserve above the four stacks (42 KiB), context,
     * peer cache and queues (~12 KiB), registration scratch (~32 KiB) and TCP. */
    for (unsigned i = 0; ; ++i) {
        if (vpn_stopping())
            return VPN_OFF;
        if (!vpn_online())
            return VPN_NO_WIFI;
        if (radio_room((wg ? 32 : 96) * 1024))
            break;
        if (i >= 125)
            return VPN_NO_MEMORY;
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    if (wg)
        return wg_session(wg);
    const microlink_config_t config = {
        .device_name = "sumios", .enable_derp = true, .enable_stun = true,
        .enable_disco = true, .streaming_map_fetch = true, .max_peers = CONFIG_ML_MAX_PEERS,
    };
    microlink_t *ml = microlink_init(&config);
    if (!ml)
        return VPN_NO_MEMORY;
    vpn_state_t result = VPN_NO_MEMORY;
    if (!vpn_stopping() && microlink_start(ml) == ESP_OK)
        result = watch(ml);

    portENTER_CRITICAL(&lock);
    current = (vpn_status_t){.state = VPN_STOPPING};
    portEXIT_CRITICAL(&lock);
    /* Keep Portal locked until every worker and the WireGuard interface are gone. */
    while (microlink_stop(ml) == ESP_ERR_TIMEOUT)
        vTaskDelay(pdMS_TO_TICKS(100));
    microlink_destroy(ml);
    return result;
}

static vpn_state_t read_profile(vpn_mode_t mode, wg_config_t *wg)
{
    unsigned limit = mode == VPN_WIREGUARD ? 4096 : 16384;
    char *data = malloc(limit + 1);
    if (!data)
        return VPN_NO_MEMORY;
    int n = vpn_read_profile(mode, data, limit);
    vpn_state_t state = n ? VPN_INVALID_PROFILE : VPN_NO_PROFILE;
    if (n > 0) {
        if (mode == VPN_WIREGUARD)
            state = wg_parse(wg, data, n);
        else
            state = vpn_openvpn_profile(data, n);
    }
    vpn_wipe(data, limit + 1);
    free(data);
    return state;
}

static void worker(void *arg)
{
    (void)arg;
    vpn_state_t result = VPN_OFF;
    if (!vpn_stopping()) {
        vpn_mode_t mode = vpn_mode();
        wg_config_t config;
        result = mode == VPN_TAILSCALE ? VPN_STARTING : read_profile(mode, &config);
        if (mode != VPN_OPENVPN && result == VPN_STARTING && !vpn_stopping()) {
            wifi_hold();
            result = session(mode == VPN_WIREGUARD ? &config : NULL);
            wifi_release();
        }
        vpn_wipe(&config, sizeof config);
    }
    portENTER_CRITICAL(&lock);
    bool erase = forget;
    if (stop)
        result = VPN_OFF;
    if (erase) {
        portEXIT_CRITICAL(&lock);
        if (!erase_identity())
            result = VPN_ERROR;
        portENTER_CRITICAL(&lock);
    }
    current = (vpn_status_t){.state = result};
    busy = false;
    portEXIT_CRITICAL(&lock);
    vTaskDelete(NULL);
}

static bool request(bool connect, bool erase, vpn_mode_t mode)
{
    portENTER_CRITICAL(&lock);
    if (portal || (connect && busy) || (erase && busy && selected != VPN_TAILSCALE)) {
        portEXIT_CRITICAL(&lock);
        return false;
    }
    if (!connect && !busy && !erase) {
        current = (vpn_status_t){.state = VPN_OFF};
        portEXIT_CRITICAL(&lock);
        return true;
    }
    bool launch = !busy;
    if (launch) {
        forget = false;
        selected = mode;
    }
    busy = true;
    stop = !connect;
    forget |= erase;
    current = (vpn_status_t){.state = connect ? VPN_STARTING : VPN_STOPPING};
    portEXIT_CRITICAL(&lock);
    unsigned stack = mode == VPN_TAILSCALE ? 6144 : 12288;
    if (launch && xTaskCreatePinnedToCore(worker, "vpn", stack, NULL, 3, NULL, 0) != pdPASS) {
        portENTER_CRITICAL(&lock);
        busy = false;
        current = (vpn_status_t){.state = VPN_NO_MEMORY};
        portEXIT_CRITICAL(&lock);
        return false;
    }
    return true;
}

bool vpn_start(vpn_mode_t mode)
{
    return (unsigned)mode <= VPN_OPENVPN && request(true, false, mode);
}

bool vpn_connect(void) { return vpn_start(VPN_TAILSCALE); }
bool vpn_disconnect(void) { return request(false, false, VPN_TAILSCALE); }
bool vpn_forget(void) { return request(false, true, VPN_TAILSCALE); }
