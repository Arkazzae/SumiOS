/* Between the closed library and the supplicant: four of its hooks go through
 * here first, two of them for the log alone, and one call the other way. */
#include "utils/includes.h"
#include "utils/common.h"
#include "utils/eloop.h"
#include "common/defs.h"
#include "common/ieee802_11_defs.h"
#include "rsn_supp/wpa.h"
#include "rsn_supp/wpa_i.h"
#include "esp_wifi_driver.h"
#include "../../wifi/crypto.h"
#include "join.h"
#undef esp_wifi_register_wpa_cb_internal
int esp_wifi_register_wpa_cb_internal(struct wpa_funcs *hooks);
#undef esp_wifi_sta_disable_wpa2_authmode_internal
void esp_wifi_sta_disable_wpa2_authmode_internal(void);
void wpa_no_more_wpa2(void);
/* esp_wpa_main.c */
int esp_supplicant_init(void);
int esp_supplicant_deinit(void);

/* The library's numbers for ciphers are the supplicant's bits. */
enum { TKIP = 1, CCMP = 3 };
_Static_assert(BIT(TKIP) == WPA_CIPHER_TKIP && BIT(CCMP) == WPA_CIPHER_CCMP, "wpa_set_bss() shifts by them");

static int (*join)(uint8_t *bssid);
static int (*parse)(uint8_t *buf, size_t len, uint32_t type, uint16_t status);
static int (*manage)(uint8_t type, uint8_t *frame, size_t len, uint8_t *sender, int8_t rssi, uint8_t channel, uint64_t tsf);
static int (*keys)(uint8_t *from, uint8_t *buf, uint32_t len);
uint8_t wpa_least = VS_WPA3;
static bool only_sae;

/* The library compares with the threshold of its configuration too. This is
 * our own look at what it is about to join. */
static bool enough(void)
{
    unsigned auth = esp_wifi_sta_get_prof_authmode_internal();
    if (wpa_least == VS_OPEN)
        return auth == NONE_AUTH && !esp_wifi_sta_prof_is_wpa_internal() && !esp_wifi_sta_prof_is_rsn_internal();
    unsigned pairwise = esp_wifi_sta_get_pairwise_cipher_internal();
    unsigned group = esp_wifi_sta_get_group_cipher_internal();
    return esp_wifi_sta_prof_is_rsn_internal() && auth != NONE_AUTH && (wpa_least < VS_WPA3 || auth == WPA3_AUTH_PSK) &&
           pairwise == CCMP && (group == CCMP || (WPA_GROUP_TKIP && group == TKIP));
}

/* An element without a key of WPA2 among its ways to join. The handshake proves
 * later that it was the access point's. */
static bool without_wpa2(uint8_t *bssid)
{
    const uint8_t *rsn = esp_wifi_sta_get_ie(bssid, WLAN_EID_RSN);
    struct wpa_ie_data d;
    return rsn && !wpa_parse_wpa_ie_rsn(rsn, rsn[1] + 2u, &d) && d.key_mgmt & WPA_KEY_MGMT_SAE &&
           !(d.key_mgmt & (WPA_KEY_MGMT_PSK | WPA_KEY_MGMT_PSK_SHA256 | WPA_KEY_MGMT_FT_PSK));
}

/* The library has chosen a network and asks the supplicant to go on. An error
 * makes it try the next one, or give up with reason 205. */
static int choose(uint8_t *bssid)
{
    if (!enough()) {
        ++wpa_facts.weak;
        return -1;
    }
    only_sae = without_wpa2(bssid);
    vs_link_reached(VS_FOUND);
    return join(bssid);
}

void wpa_no_more_wpa2(void)
{
    only_sae = true;
    esp_wifi_sta_disable_wpa2_authmode_internal();
}

/* An access point may ask for the same commit with a token in it. The
 * supplicant reads the token's header, 5 octets, before it looks at the size. */
static int answer(uint8_t *buf, size_t len, uint32_t type, uint16_t status)
{
    if (type == 1 && status == WLAN_STATUS_ANTI_CLOGGING_TOKEN_REQ && len < 5)
        return -1;
    if (status && status != WLAN_STATUS_SAE_HASH_TO_ELEMENT)
        vs_link.sae = status;
    int error = parse(buf, len, type, status);
    if (!error)
        vs_link_reached(type == 1 ? VS_COMMIT : VS_CONFIRM);
    return error;
}

/* An answer to authentication, whatever its status, or to association. The
 * frame begins behind its header. */
static int managed(uint8_t type, uint8_t *frame, size_t len, uint8_t *sender, int8_t rssi, uint8_t channel, uint64_t tsf)
{
    vs_link_heard(channel, rssi);
    return manage(type, frame, len, sender, rssi, channel, tsf);
}

/* Bits of the key information, IEEE 802.11 12.7.2. */
static int keyed(uint8_t *from, uint8_t *buf, uint32_t len)
{
    enum { PAIRWISE = 0x08, ACK = 0x80, MIC = 0x100 };
    unsigned info = len > 6 && buf[1] == 3 ? (buf[5] << 8 | buf[6]) & (PAIRWISE | ACK | MIC) : 0;
    if (info == (PAIRWISE | ACK))
        vs_link_reached(VS_KEY_1);
    else if (info == (PAIRWISE | ACK | MIC))
        vs_link_reached(VS_KEY_3);
    return keys(from, buf, len);
}

int wpa_register(struct wpa_funcs *hooks)
{
    join = hooks->wpa_sta_connect;
    parse = hooks->wpa3_parse_sae_msg;
    manage = hooks->wpa_sta_rx_mgmt;
    keys = hooks->wpa_sta_rx_eapol;
    hooks->wpa_sta_connect = choose;
    hooks->wpa3_parse_sae_msg = answer;
    hooks->wpa_sta_rx_mgmt = managed;
    hooks->wpa_sta_rx_eapol = keyed;
    return esp_wifi_register_wpa_cb_internal(hooks);
}

int wpa_begin(void)
{
    /* The S-box is made by whoever needs it first, and a second CPU could find
     * it half made. */
    wifi_aes_t aes;
    static const uint8_t none[16];
    wifi_aes_key(&aes, none);
    int error = esp_supplicant_init();
    /* It goes on when the timers could not start. They do nothing the second
     * time if they did. */
    return error ? error : eloop_init() ? ESP_ERR_NO_MEM : ESP_OK;
}

void wpa_end(void)
{
    esp_supplicant_deinit();
    wpa_loop_end();
}

bool wpa_by_sae(void)
{
    return wpa_least != VS_OPEN && gWpaSm.key_mgmt == WPA_KEY_MGMT_SAE;
}

bool wpa_only_sae(void) { return wpa_by_sae() && only_sae; }
