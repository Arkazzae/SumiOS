/* Between the closed library and the supplicant: two of its hooks go through
 * here first. */
#include "utils/includes.h"
#include "utils/common.h"
#include "utils/eloop.h"
#include "common/defs.h"
#include "common/ieee802_11_defs.h"
#include "rsn_supp/wpa.h"
#include "rsn_supp/wpa_i.h"
#include "esp_wifi_driver.h"
#include "../../wifi/crypto.h"
#undef esp_wifi_register_wpa_cb_internal
int esp_wifi_register_wpa_cb_internal(struct wpa_funcs *hooks);
/* esp_wpa_main.c */
int esp_supplicant_init(void);
int esp_supplicant_deinit(void);

/* The library's numbers for ciphers are the supplicant's bits. */
enum { TKIP = 1, CCMP = 3 };
_Static_assert(BIT(TKIP) == WPA_CIPHER_TKIP && BIT(CCMP) == WPA_CIPHER_CCMP, "wpa_set_bss() shifts by them");

static int (*join)(uint8_t *bssid);
static int (*parse)(uint8_t *buf, size_t len, uint32_t type, uint16_t status);

/* The library has chosen a network and asks the supplicant to go on. An error
 * makes it try the next one, or give up with reason 205. */
static int choose(uint8_t *bssid)
{
    unsigned pairwise = esp_wifi_sta_get_pairwise_cipher_internal();
    unsigned group = esp_wifi_sta_get_group_cipher_internal();
    if (pairwise != CCMP || (group != CCMP && !(WPA_GROUP_TKIP && group == TKIP))) {
        ++wpa_facts.weak;
        return -1;
    }
    return join(bssid);
}

/* An access point may ask for the same commit with a token in it. The
 * supplicant reads the token's header, 5 octets, before it looks at the size. */
static int answer(uint8_t *buf, size_t len, uint32_t type, uint16_t status)
{
    if (type == 1 && status == WLAN_STATUS_ANTI_CLOGGING_TOKEN_REQ && len < 5)
        return -1;
    return parse(buf, len, type, status);
}

int wpa_register(struct wpa_funcs *hooks)
{
    join = hooks->wpa_sta_connect;
    parse = hooks->wpa3_parse_sae_msg;
    hooks->wpa_sta_connect = choose;
    hooks->wpa3_parse_sae_msg = answer;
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
    return gWpaSm.key_mgmt == WPA_KEY_MGMT_SAE;
}
