#include "vendor_wpa_library.h"
#include "../vendor/heap.h"
#include "../vendor/kernel.h"
#include "../vendor/wpa/port.h"
#include "utils/includes.h"
#include "utils/common.h"
#include "common/defs.h"
#include "common/ieee802_11_defs.h"
#include "esp_wifi.h"
#include "esp_wifi_crypto_types.h"
#include "common/wpa_common.h"
#include "esp_private/wifi.h"
#include "esp_wifi_driver.h"
#include <stdlib.h>
#undef esp_wifi_register_wpa_cb_internal

/* The library's milliseconds for each part of a connection. The scan and the
 * handshake are shorter here. */
enum { SCAN = 1500, ANSWER = 1000, CONFIRM = 2000, HANDSHAKE = 5000 };
enum { NETWORKS = 4, ELEMENTS = 300, BEACON = 0x80, PROBE = 0x50, AUTH = 0xb0, ASSOC = 0x00, ASSOC_RESP = 0x10,
       DISASSOC = 0xa0, DEAUTH = 0xc0, ACTION = 0xd0 };
enum { OPEN = 0, SAE = 3, COMMIT = 1, SAE_CONFIRM = 2 };

typedef struct {
    uint8_t bssid[6], ie[ELEMENTS];
    size_t size;
    int8_t rssi;
    bool heard, tried, privacy;
} network_t;

typedef struct {
    uint8_t key[32], seq[6];
    size_t size;
    int alg;
} link_key_t;

static enum { OFF, IDLE, SCANNING, AUTHENTICATING, CONFIRMING, ASSOCIATING, SHAKING, JOINED } state;
static struct wpa_funcs *hooks;
static eapol_txcb_t sent_eapol;
static uint32_t registered;                     /* subtypes that hook 84 wants */
static uint64_t deadline;
static network_t networks[NETWORKS], *network;  /* the one being joined */
static wifi_config_t config;
static struct wifi_ssid ssid;
static uint8_t own[6], password[65], pmk[32], no_identifier[33];
static uint8_t renew_pmk, pairwise, group, authmode;
static bool pmf, h2e;
static struct { uint8_t copy[256], *live; size_t size; } extra[WIFI_APPIE_RAM_MAX];
static link_key_t ptk, gtk[4], igtk;
static unsigned igtk_id;
static uint64_t sent_pn, heard_pn, heard_group[4], heard_mgmt;
static unsigned ending;                         /* a reason, once the hook is back */
static bool go;                                 /* the supplicant agreed */
static struct { uint8_t data[512]; size_t size; } eapol;
bool library_unheard, library_wpa3_only, library_careless;

static void arm(uint32_t ms) { deadline = vk_now() + (uint64_t)ms * 1000; }

static const uint8_t *element(const network_t *n, uint8_t id)
{
    for (size_t i = 0; i + 2 <= n->size && i + 2 + n->ie[i + 1] <= n->size; i += 2u + n->ie[i + 1])
        if (n->ie[i] == id)
            return n->ie + i;
    return NULL;
}

static size_t header(uint8_t *f, uint8_t kind, const uint8_t *to)
{
    static uint16_t sequence;
    memset(f, 0, 24);
    f[0] = kind;
    memcpy(f + 4, to, 6);
    memcpy(f + 10, own, 6);
    memcpy(f + 16, network->bssid, 6);
    sequence += 16;
    f[22] = (uint8_t)sequence;
    f[23] = (uint8_t)(sequence >> 8);
    return 24;
}

/* Under the pairwise key once there is one, as the hardware does it. */
static void transmit(uint8_t *f, size_t size, size_t head)
{
    if (!ptk.size) {
        library_sent(f, size);
        return;
    }
    uint8_t pn[6];
    size_t n = 0;
    ++sent_pn;
    for (unsigned i = 0; i < 6; ++i)
        pn[5 - i] = (uint8_t)(sent_pn >> 8 * i);
    uint8_t in[2400];
    memcpy(in, f, head);                        /* it wants room for its own 8 */
    memcpy(in + head + 8, f + head, size - head);
    uint8_t *out = wpa_crypto.ccmp_encrypt(ptk.key, in, size, head, pn, 0, &n);
    if (out)
        library_sent(out, n);
    vk_free(out);
}

static void leave(uint8_t kind, unsigned reason)
{
    uint8_t f[26];
    header(f, kind, network->bssid);
    f[24] = (uint8_t)reason;
    f[25] = 0;
    if (ptk.size && pmf)
        transmit(f, sizeof f, 24);
    else
        library_sent(f, sizeof f);
}

/* The state in the words of the library's log, and the frame behind it. */
static void moves(const char *to, unsigned code)
{
    static const char *now = "init";
    library_state(now, to, code);
    now = to;
}

/* `code`: the status or the reason in the frame that ended it, and its kind. */
static void finish_for(unsigned reason, unsigned code)
{
    moves("init", code);
    wifi_event_sta_disconnected_t e = {.reason = (uint8_t)reason, .rssi = network ? network->rssi : -128, .ssid_len = (uint8_t)ssid.len};
    memcpy(e.ssid, ssid.ssid, (size_t)ssid.len);
    if (network)
        memcpy(e.bssid, network->bssid, 6);
    state = IDLE;
    network = NULL;
    ending = 0;
    go = false;
    eapol.size = 0;
    memset(&ptk, 0, sizeof ptk);
    memset(gtk, 0, sizeof gtk);
    memset(&igtk, 0, sizeof igtk);
    hooks->wpa_sta_disconnected_cb((uint8_t)reason);
    library_event(WIFI_EVENT_STA_DISCONNECTED, &e, sizeof e);
}

static void finish(unsigned reason) { finish_for(reason, reason < 64 ? reason << 8 : 0); }

/* What ieee80211_parse_rsn() keeps of an RSN element. */
static uint8_t cipher(const uint8_t *s)
{
    static const uint8_t numbers[] = {0, 32, 1, 32, 3};
    return s[0] == 0 && s[1] == 0x0f && s[2] == 0xac && s[3] < sizeof numbers ? numbers[s[3]] : 32;
}

static bool fits(network_t *n)
{
    const uint8_t *e = element(n, WLAN_EID_RSN), *x = element(n, WLAN_EID_RSNX);
    wifi_wpa_ie_t ie;
    unsigned least = library_careless ? WIFI_AUTH_OPEN : config.sta.threshold.authmode;
    if (!e && !n->privacy) {
        authmode = NONE_AUTH;
        pmf = h2e = false;
        group = pairwise = 0;
        return least == WIFI_AUTH_OPEN;
    }
    if (!e || e[1] < 18 || hooks->wpa_parse_wpa_ie(e, e[1] + 2u, &ie))
        return false;
    group = cipher(e + 4);
    pairwise = 32;
    for (unsigned i = 0; i < e[8]; ++i) {
        uint8_t c = cipher(e + 10 + 4 * i);
        if (c == 3 || (c == 1 && pairwise == 32))
            pairwise = c;
    }
    pmf = config.sta.pmf_cfg.capable && ie.capabilities & WPA_CAPABILITY_MFPC;
    if (ie.key_mgmt & WPA_KEY_MGMT_SAE && pmf)
        authmode = WPA3_AUTH_PSK;
    else if (library_wpa3_only)
        return false;
    else if (ie.key_mgmt & WPA_KEY_MGMT_PSK_SHA256)
        authmode = WPA2_AUTH_PSK_SHA256;
    else if (ie.key_mgmt & WPA_KEY_MGMT_PSK)
        authmode = WPA2_AUTH_PSK;
    else
        return false;
    if ((ie.capabilities & WPA_CAPABILITY_MFPR && !pmf) || (least >= WIFI_AUTH_WPA3_PSK && authmode != WPA3_AUTH_PSK))
        return false;
    h2e = authmode == WPA3_AUTH_PSK && x && x[1] && x[2] >> 5 & 1 && config.sta.sae_pwe_h2e != WPA3_SAE_PWE_HUNT_AND_PECK;
    return true;
}

static void authenticate(unsigned transaction)
{
    uint8_t f[600];
    size_t n = header(f, AUTH, network->bssid), size = 0;
    uint8_t *body = NULL;
    unsigned alg = OPEN, status = 0;
    if (authmode == WPA3_AUTH_PSK) {
        body = hooks->wpa3_build_sae_msg(network->bssid, transaction, &size);
        if (!body && size == (size_t)-1) {
            ending = WIFI_REASON_AUTH_FAIL;
            return;
        }
        /* Without a body it has a key from before. */
        if (body) {
            alg = SAE;
            status = h2e && transaction == COMMIT ? 126 : 0;
        }
    }
    f[n++] = (uint8_t)alg;
    f[n++] = 0;
    f[n++] = (uint8_t)transaction;
    f[n++] = 0;
    f[n++] = (uint8_t)status;
    f[n++] = 0;
    if (body)
        memcpy(f + n, body, size);
    library_sent(f, n + size);
    if (transaction == COMMIT)
        moves("auth", AUTH);
    state = transaction == COMMIT ? AUTHENTICATING : CONFIRMING;
    arm(transaction == COMMIT ? ANSWER : CONFIRM);
}

static void associate(void)
{
    uint8_t f[800];
    size_t n = header(f, ASSOC, network->bssid);
    memcpy(f + n, "\x11\0\x0a\0\0", 5);
    n += 5;
    f[n++] = (uint8_t)ssid.len;
    memcpy(f + n, ssid.ssid, (size_t)ssid.len);
    n += (size_t)ssid.len;
    /* The first behind two octets of its own, as long as the element says. */
    const uint8_t *rsn = extra[WIFI_APPIE_RSN].live;
    if (rsn) {
        memcpy(f + n, rsn + 2, rsn[3] + 2u);
        n += rsn[3] + 2u;
    }
    memcpy(f + n, extra[WIFI_APPIE_ASSOC_REQ].copy, extra[WIFI_APPIE_ASSOC_REQ].size);
    n += extra[WIFI_APPIE_ASSOC_REQ].size;
    library_sent(f, n);
    moves("assoc", 0);
    state = ASSOCIATING;
    arm(ANSWER);
}

/* The strongest first, and the next when the supplicant refuses one. */
static void choose(void)
{
    bool compatible = false, any = false;
    for (;;) {
        network = NULL;
        for (network_t *n = networks; n < networks + NETWORKS; ++n) {
            const uint8_t *name = n->heard ? element(n, WLAN_EID_SSID) : NULL;
            if (!name || name[1] != ssid.len || memcmp(name + 2, ssid.ssid, name[1]))
                continue;
            any = true;
            if (!n->tried && (!network || (config.sta.sort_method == WIFI_CONNECT_AP_BY_SIGNAL && n->rssi > network->rssi)))
                network = n;
        }
        if (!network)
            break;
        network->tried = true;
        if (!fits(network))
            continue;
        compatible = true;
        go = false;
        if (!hooks->wpa_sta_connect(network->bssid) && go) {
            authenticate(COMMIT);
            return;
        }
    }
    finish(compatible ? WIFI_REASON_CONNECTION_FAIL
           : any ? WIFI_REASON_NO_AP_FOUND_W_COMPATIBLE_SECURITY : WIFI_REASON_NO_AP_FOUND);
}

void library_run(void)
{
    static const uint8_t late[] = {[AUTHENTICATING] = WIFI_REASON_AUTH_EXPIRE, [CONFIRMING] = WIFI_REASON_AUTH_EXPIRE,
                                   [ASSOCIATING] = WIFI_REASON_DISASSOC_DUE_TO_INACTIVITY, [SHAKING] = WIFI_REASON_HANDSHAKE_TIMEOUT};
    for (;;) {
        if (eapol.size) {
            size_t n = eapol.size;
            eapol.size = 0;
            if (sent_eapol)
                sent_eapol(eapol.data, n, library_unheard);
        } else if (ending && network) {
            leave(DEAUTH, ending);
            finish(ending);
        } else if (state >= SCANNING && state < JOINED && vk_now() >= deadline) {
            if (state == SCANNING)
                choose();
            else
                finish(late[state]);
        } else {
            return;
        }
    }
}

static void on_auth(const uint8_t *b, size_t size)
{
    if (size < 6 || state < AUTHENTICATING || state > CONFIRMING)
        return;
    unsigned alg = b[0] | b[1] << 8, transaction = b[2] | b[3] << 8, status = b[4] | b[5] << 8;
    if (alg == OPEN) {
        if (state == AUTHENTICATING && transaction == 2) {
            if (status)
                finish_for(WIFI_REASON_AUTH_FAIL, status << 8 | AUTH);
            else
                associate();
        }
        return;
    }
    if (alg != SAE)
        return;
    if (status && status != 76 && status != 126 && status != 127) {
        finish_for(WIFI_REASON_AUTH_FAIL, status << 8 | AUTH);
        return;
    }
    /* As large as it is, so that reading on is seen. */
    uint8_t *body = malloc(size - 6 ? size - 6 : 1);
    memcpy(body, b + 6, size - 6);
    int error = hooks->wpa3_parse_sae_msg(body, size - 6, transaction, (uint16_t)status);
    free(body);
    if (error == ESP_ERR_WIFI_DISCARD)
        return;
    if (error)
        finish(WIFI_REASON_AUTH_FAIL);
    else if (transaction == COMMIT)
        authenticate(status == 76 ? COMMIT : SAE_CONFIRM);
    else
        associate();
}

/* 12.5.4: the MIC element at the end of a frame to everybody. */
static bool genuine(const uint8_t *f, size_t size)
{
    if (!igtk.size || size < 24 + 18)
        return false;
    const uint8_t *e = f + size - 18;
    uint64_t pn = 0;
    for (unsigned i = 0; i < 6; ++i)
        pn |= (uint64_t)e[4 + i] << 8 * i;
    if (e[0] != 76 || e[1] != 16 || (unsigned)(e[2] | e[3] << 8) != igtk_id || pn <= heard_mgmt)
        return false;
    uint8_t in[600], mac[16];
    size_t n = 20;
    in[0] = f[0];
    in[1] = f[1] & (uint8_t)~0x38;
    memcpy(in + 2, f + 4, 18);
    memcpy(in + n, f + 24, size - 24);
    n += size - 24;
    memset(in + n - 8, 0, 8);
    if (wpa_crypto.omac1_aes_128(igtk.key, in, n, mac) || memcmp(mac, f + size - 8, 8))
        return false;
    heard_mgmt = pn;
    return true;
}

static void on_data(const uint8_t *f, size_t size)
{
    size_t head = f[0] & 0x80 ? 26 : 24;
    if (state < SHAKING || size < head || memcmp(f + 10, network->bssid, 6))
        return;
    const uint8_t *body = f + head;
    uint8_t *open = NULL;
    size -= head;
    if (f[1] & 0x40) {
        if (size < 16)
            return;
        bool everybody = f[4] & 1;
        unsigned id = everybody ? body[3] >> 6 : 0;
        link_key_t *k = everybody ? &gtk[id] : &ptk;
        uint64_t *last = everybody ? &heard_group[id] : &heard_pn;
        uint64_t pn = body[0] | (uint64_t)body[1] << 8;
        for (unsigned i = 0; i < 4; ++i)
            pn |= (uint64_t)body[4 + i] << (16 + 8 * i);
        if (!k->size || pn <= *last)
            return;
        open = wpa_crypto.ccmp_decrypt(k->key, f, body, size, &size, false);
        if (!open)
            return;
        *last = pn;
        body = open;
    }
    if (size >= 8 && body[6] == 0x88 && body[7] == 0x8e) {
        /* Even in the clear when there is a key: the harder case. */
        uint8_t *copy = malloc(size - 8 + 1);
        memcpy(copy, body + 8, size - 8);
        uint8_t from[6];
        memcpy(from, f + 16, 6);
        copy = realloc(copy, size - 8 ? size - 8 : 1);
        hooks->wpa_sta_rx_eapol(from, copy, (u32)(size - 8));
        free(copy);
    } else if (size >= 8 && (open || authmode == NONE_AUTH)) {
        uint8_t e[2400];
        memcpy(e, f + 4, 6);
        memcpy(e + 6, f + 16, 6);
        memcpy(e + 12, body + 6, size - 6);
        library_delivered(e, size + 6);
    }
    vk_free(open);
}

void library_receive(const uint8_t *f, size_t size, int8_t rssi)
{
    if (size < 24 || state == OFF)
        return;
    bool ours = !memcmp(f + 4, own, 6), everybody = f[4] & 1;
    if (f[0] == BEACON || f[0] == PROBE) {
        network_t *n = networks;
        while (n < networks + NETWORKS && n->heard && memcmp(n->bssid, f + 16, 6))
            ++n;
        if (state != SCANNING || n == networks + NETWORKS || size < 36 || size - 36 > ELEMENTS ||
            f[36] || f[37] != ssid.len || size < 38u + f[37] || memcmp(f + 38, ssid.ssid, f[37]))
            return;
        n->privacy = f[34] & 0x10;
        memcpy(n->bssid, f + 16, 6);
        memcpy(n->ie, f + 36, size - 36);
        n->size = size - 36;
        n->rssi = rssi;
        n->heard = true;
    } else if (network && (ours || everybody) && !memcmp(f + 16, network->bssid, 6) && !(f[0] & 0x0c)) {
        uint8_t kind = f[0], *open = NULL;
        const uint8_t *b = f + 24;
        size -= 24;
        /* With protection an end that anybody can send is no end. */
        if ((kind == DEAUTH || kind == DISASSOC) && pmf && ptk.size) {
            if (everybody ? !genuine(f, size + 24)
                          : !(f[1] & 0x40) || !(open = wpa_crypto.ccmp_decrypt(ptk.key, f, b, size, &size, false)))
                return;
            b = open ? open : b;
        }
        /* Without its header. An answer to association only when it is a yes. */
        if (registered >> (kind >> 4) & 1 && (kind != ASSOC_RESP || (state == ASSOCIATING && size >= 6 && !(b[2] | b[3])))) {
            uint8_t from[6], *body = malloc(size ? size : 1);
            const uint8_t *channel = element(network, WLAN_EID_DS_PARAMS);
            memcpy(from, f + 10, 6);
            memcpy(body, b, size);
            hooks->wpa_sta_rx_mgmt(kind >> 4, body, size, from, rssi, channel ? channel[2] : 6, vk_now());
            free(body);
        }
        if (kind == AUTH) {
            on_auth(b, size);
        } else if (kind == ASSOC_RESP && state == ASSOCIATING && size >= 6) {
            if (b[2] | b[3]) {
                finish_for(WIFI_REASON_ASSOC_FAIL, (unsigned)(b[2] | b[3] << 8) << 8 | ASSOC_RESP);
            } else {
                moves("run", ASSOC_RESP);
                state = SHAKING;
                arm(HANDSHAKE);
                if (authmode == NONE_AUTH)
                    esp_wifi_auth_done_internal();
            }
        } else if ((kind == DEAUTH || kind == DISASSOC) && size >= 2) {
            finish_for(b[0], (unsigned)(b[0] | b[1] << 8) << 8 | kind);
        }
        vk_free(open);
    } else if (network && (f[0] & 0x0c) == 0x08 && (ours || everybody)) {
        on_data(f, size);
    }
    library_run();
}

bool library_send(const uint8_t *ether, size_t size)
{
    return state == JOINED && !esp_wifi_internal_tx(WIFI_IF_STA, (void *)(uintptr_t)ether, (uint16_t)size);
}

bool library_start(const uint8_t mac[6])
{
    memcpy(own, mac, 6);
    state = IDLE;
    return hooks->wpa_sta_init();
}

void library_stop(void)
{
    if (network)
        finish(WIFI_REASON_ASSOC_LEAVE);
    hooks->wpa_sta_deinit();
    state = OFF;
    memset(networks, 0, sizeof networks);
    memset(&config, 0, sizeof config);
}

/* From here on: what the supplicant and vendor/wpa/join.c call. */

int esp_wifi_register_wpa_cb_internal(struct wpa_funcs *cb);
int esp_wifi_register_wpa_cb_internal(struct wpa_funcs *cb) { hooks = cb; return ESP_OK; }

/* It frees what the supplicant allocated. */
int esp_wifi_unregister_wpa_cb_internal(void)
{
    vk_free(hooks);
    hooks = NULL;
    return ESP_OK;
}

esp_err_t esp_wifi_set_config(wifi_interface_t interface, wifi_config_t *conf)
{
    if (interface != WIFI_IF_STA || state == OFF)
        return ESP_ERR_WIFI_IF;
    size_t n = strnlen((const char *)conf->sta.ssid, sizeof conf->sta.ssid);
    bool same = (size_t)ssid.len == n && !memcmp(ssid.ssid, conf->sta.ssid, n) &&
                !memcmp(password, conf->sta.password, 64);
    config = *conf;
    ssid.len = (int)n;
    memcpy(ssid.ssid, conf->sta.ssid, sizeof ssid.ssid);
    memcpy(password, conf->sta.password, 64);
    if (!same) {
        renew_pmk = 1;
        library_wpa3_only = false;
        hooks->wpa_config_reload();
    }
    hooks->wpa_config_done();
    return ESP_OK;
}

esp_err_t esp_wifi_get_config(wifi_interface_t interface, wifi_config_t *conf)
{
    (void)interface;
    *conf = config;
    return ESP_OK;
}

esp_err_t esp_wifi_connect_internal(void);
esp_err_t esp_wifi_connect_internal(void)
{
    if (state != IDLE)
        return ESP_ERR_WIFI_CONN;
    memset(networks, 0, sizeof networks);
    state = SCANNING;
    arm(SCAN);
    return ESP_OK;
}
esp_err_t esp_wifi_connect(void) { return esp_wifi_connect_internal(); }

esp_err_t esp_wifi_disconnect_internal(void);
esp_err_t esp_wifi_disconnect_internal(void)
{
    if (state < SCANNING)
        return ESP_ERR_WIFI_NOT_CONNECT;
    if (state >= SHAKING)
        leave(DISASSOC, WIFI_REASON_ASSOC_LEAVE);
    finish(WIFI_REASON_ASSOC_LEAVE);
    return ESP_OK;
}

esp_err_t esp_wifi_sta_connect_internal(const uint8_t *bssid)
{
    go = !memcmp(bssid, network->bssid, 6);
    return go ? ESP_OK : ESP_FAIL;
}

void esp_wifi_deauthenticate_internal(u8 reason) { ending = reason; }
esp_err_t esp_wifi_internal_issue_disconnect(uint8_t reason) { ending = reason; return ESP_OK; }

bool esp_wifi_auth_done_internal(void)
{
    if (state != SHAKING)
        return state == JOINED;
    state = JOINED;
    hooks->wpa_sta_connected_cb(network->bssid);
    const uint8_t *channel = element(network, WLAN_EID_DS_PARAMS);
    wifi_event_sta_connected_t e = {.ssid_len = (uint8_t)ssid.len, .channel = channel ? channel[2] : 6,
        .authmode = authmode == WPA3_AUTH_PSK ? WIFI_AUTH_WPA3_PSK : authmode ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN};
    memcpy(e.ssid, ssid.ssid, (size_t)ssid.len);
    memcpy(e.bssid, network->bssid, 6);
    library_event(WIFI_EVENT_STA_CONNECTED, &e, sizeof e);
    return true;
}

int esp_wifi_internal_tx(wifi_interface_t interface, void *buffer, uint16_t size)
{
    const uint8_t *e = buffer;
    uint8_t f[2400];
    if (interface != WIFI_IF_STA || !network || size < 14 || size > 1514)
        return ESP_FAIL;
    header(f, 0x08, network->bssid);
    f[1] = 1;
    memcpy(f + 16, e, 6);
    memcpy(f + 24, "\xaa\xaa\x03\0\0", 6);
    memcpy(f + 30, e + 12, size - 12u);
    transmit(f, size + 18u, 24);
    if (e[12] == 0x88 && e[13] == 0x8e) {
        eapol.size = size - 14u;
        memcpy(eapol.data, e + 14, eapol.size);
    }
    return ESP_OK;
}

int esp_wifi_register_eapol_txdonecb_internal(eapol_txcb_t fn) { sent_eapol = fn; return ESP_OK; }
esp_err_t esp_wifi_register_mgmt_frame_internal(uint32_t type, uint32_t subtype)
{
    (void)subtype;
    registered = type;
    return ESP_OK;
}

/* With the flag it keeps the address, puts the size there and reads the element
 * when it is needed: the supplicant writes it after this call. */
int esp_wifi_set_appie_internal(uint8_t type, uint8_t *ie, uint16_t len, uint8_t flag)
{
    if (type >= WIFI_APPIE_RAM_MAX || len > sizeof extra[0].copy)
        return ESP_FAIL;
    extra[type].size = len;
    extra[type].live = flag ? ie : NULL;
    if (flag)
        memcpy(ie, &len, 2);
    else if (len)
        memcpy(extra[type].copy, ie, len);
    return ESP_OK;
}

int esp_wifi_unset_appie_internal(uint8_t type)
{
    if (type < WIFI_APPIE_RAM_MAX) {
        extra[type].size = 0;
        extra[type].live = NULL;
    }
    return ESP_OK;
}

int esp_wifi_set_sta_key_internal(int alg, u8 *addr, int key_idx, int set_tx, u8 *seq, size_t seq_len,
                                  u8 *key, size_t key_len, enum key_flag flag)
{
    (void)set_tx;
    if (alg == WIFI_WPA_ALG_NONE || key_len > sizeof ptk.key || seq_len < 6 || !network || memcmp(addr, network->bssid, 6))
        return ESP_FAIL;
    bool two = flag & KEY_FLAG_PAIRWISE;
    link_key_t *k = two ? &ptk : &gtk[key_idx & 3];
    k->alg = alg;
    k->size = key_len;
    memcpy(k->key, key, key_len);
    /* A key starts to count at zero, also when it was there before: what makes
     * installing one twice dangerous. */
    if (two)
        sent_pn = heard_pn = 0;
    else
        heard_group[key_idx & 3] = 0;
    for (unsigned i = 0; !two && i < 6; ++i)
        heard_group[key_idx & 3] |= (uint64_t)seq[i] << 8 * i;
    library_key(two, (unsigned)alg, (unsigned)key_idx, key, key_len, seq);
    return ESP_OK;
}

int esp_wifi_get_sta_key_internal(uint8_t *ifx, int *alg, u8 *addr, int *key_idx, u8 *key, size_t key_len,
                                  enum key_flag flag)
{
    const link_key_t *k = flag & KEY_FLAG_GROUP ? &gtk[*key_idx & 3] : &ptk;
    if (!k->size || !network)
        return ESP_FAIL;
    *ifx = 0;
    *alg = k->alg;
    memcpy(addr, network->bssid, 6);
    memcpy(key, k->key, key_len < k->size ? key_len : k->size);
    return ESP_OK;
}

int esp_wifi_set_igtk_internal(uint8_t if_index, const wifi_wpa_igtk_t *k)
{
    static const uint8_t zero[8];
    if (if_index)
        return ESP_FAIL;
    igtk.size = 16;
    memcpy(igtk.key, k->igtk, 16);
    igtk_id = k->keyid[0] | (unsigned)k->keyid[1] << 8;
    heard_mgmt = 0;
    for (unsigned i = 0; i < 6; ++i)
        heard_mgmt |= (uint64_t)k->pn[i] << 8 * i;
    library_key(false, WIFI_WPA_ALG_IGTK, igtk_id, igtk.key, 16, zero);
    return ESP_OK;
}

int esp_wifi_get_macaddr_internal(uint8_t if_index, uint8_t *mac)
{
    memcpy(mac, own, 6);
    return if_index ? ESP_FAIL : ESP_OK;
}

uint8_t *esp_wifi_sta_get_ie(u8 *bssid, uint8_t id)
{
    for (network_t *n = networks; n < networks + NETWORKS; ++n)
        if (n->heard && !memcmp(n->bssid, bssid, 6))
            return (uint8_t *)(uintptr_t)element(n, id);
    return NULL;
}

wifi_cipher_type_t esp_wifi_sta_get_mgmt_group_cipher(void)
{
    return pmf ? WIFI_CIPHER_TYPE_AES_CMAC128 : WIFI_CIPHER_TYPE_NONE;
}

int esp_wifi_ipc_internal(wifi_ipc_config_t *cfg, bool sync) { (void)sync; return cfg->fn(cfg->arg); }
bool current_task_is_wifi_task(void);
bool current_task_is_wifi_task(void) { return true; }
struct wifi_ssid *esp_wifi_sta_get_prof_ssid_internal(void) { return &ssid; }
uint8_t *esp_wifi_sta_get_prof_password_internal(void) { return password; }
uint8_t *esp_wifi_sta_get_ap_info_prof_pmk_internal(void) { return pmk; }
uint8_t *esp_wifi_sta_get_sae_identifier_internal(void) { return no_identifier; }
uint8_t esp_wifi_sta_get_prof_authmode_internal(void) { return authmode; }
uint8_t esp_wifi_sta_get_pairwise_cipher_internal(void) { return pairwise; }
uint8_t esp_wifi_sta_get_group_cipher_internal(void) { return group; }
uint8_t esp_wifi_sta_get_reset_nvs_pmk_internal(void) { return renew_pmk; }
uint8_t esp_wifi_sta_set_reset_nvs_pmk_internal(uint8_t flag) { return renew_pmk = flag; }
uint16_t esp_wifi_sta_pmf_enabled(void) { return pmf; }
uint16_t esp_wifi_get_spp_attrubute_internal(uint8_t ifx) { (void)ifx; return 0; }
bool esp_wifi_sta_prof_is_rsn_internal(void) { return authmode != NONE_AUTH; }
bool esp_wifi_sta_prof_is_wpa_internal(void) { return false; }
bool esp_wifi_sta_prof_is_wapi_internal(void) { return false; }
bool esp_wifi_sta_is_ap_notify_completed_rsne_internal(void) { return true; }
bool esp_wifi_use_supp_pmk_cache(void) { return true; }
int esp_wifi_sta_update_ap_info_internal(void) { return ESP_OK; }
int esp_wifi_get_wps_status_internal(void) { return WPS_STATUS_DISABLE; }
void *esp_wifi_get_hostap_private_internal(void) { return NULL; }
void esp_wifi_sta_disable_sae_pk_internal(void) {}
void esp_wifi_sta_disable_owe_trans_internal(void) {}
void esp_wifi_enable_sae_pk_only_mode_internal(void) {}
#undef esp_wifi_sta_disable_wpa2_authmode_internal
void esp_wifi_sta_disable_wpa2_authmode_internal(void);
void esp_wifi_sta_disable_wpa2_authmode_internal(void) { library_wpa3_only = config.sta.transition_disable; }
esp_err_t esp_wifi_get_max_tx_power(int8_t *power) { *power = 80; return ESP_OK; }
esp_err_t esp_wifi_send_mgmt_frm_internal(const wifi_mgmt_frm_req_t *req) { (void)req; return ESP_FAIL; }

/* The numbers of esp_wifi_types_generic.h for what the library calls the
 * internal way to make a point: 0 the loop, 1 the hash, 2 both. */
uint8_t esp_wifi_get_config_sae_pwe_h2e_internal(uint8_t ifx)
{
    (void)ifx;
    return config.sta.sae_pwe_h2e == WPA3_SAE_PWE_BOTH ? 2 : config.sta.sae_pwe_h2e == WPA3_SAE_PWE_HASH_TO_ELEMENT;
}

/* For an access point and for a log. The chip's linker leaves the callers out,
 * this one wants the names. */
void wpa_receive(void);
void wpa_receive(void) { abort(); }
int wpa_snprintf_hex(char *buf, size_t buf_size, const u8 *data, size_t len)
{
    (void)buf, (void)buf_size, (void)data, (void)len;
    abort();
}
