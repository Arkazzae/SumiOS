/* What Espressif's Wi-Fi library calls besides its table, and the parts of it
 * that are left out. The library declares those weak, so an empty function
 * here keeps the real one out of the image: no access point, no Wi-Fi Aware,
 * no distance measurement, no beacon statistics (the only code in it that
 * uses the FPU). */
#include "heap.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define EMPTY(name) void name(void); void name(void) {}
#define ZERO(name) int name(void); int name(void) { return 0; }

/* Distance measurement */
ZERO(ieee80211_ftm_attach)
EMPTY(ftm_initiator_cleanup)

/* Access point */
EMPTY(net80211_softap_funcs_init)
ZERO(ieee80211_ap_try_sa_query)
ZERO(ieee80211_ap_sa_query_timeout)
ZERO(add_mic_ie_bip)
EMPTY(ieee80211_free_beacon_eb)
ZERO(ieee80211_pwrsave)
EMPTY(cnx_node_remove)
ZERO(ieee80211_set_tim)
ZERO(ieee80211_is_bufferable_mmpdu)
EMPTY(cnx_node_leave)
EMPTY(ieee80211_beacon_construct)
ZERO(ieee80211_assoc_resp_construct)
ZERO(ieee80211_alloc_proberesp)
ZERO(hostap_query_mac_in_list)
ZERO(hostap_add_in_mac_list)
ZERO(hostap_del_mac_info_from_list)
EMPTY(create_new_bss_for_sa_query_failed_sta)

/* Wi-Fi Aware */
ZERO(nan_start)
ZERO(nan_stop)
ZERO(nan_input)
EMPTY(nan_sm_handle_event)
ZERO(wifi_create_nan)
ZERO(wifi_nan_set_config_local)
ZERO(nan_dp_post_tx)
EMPTY(nan_dp_delete_peer)
ZERO(nan_dp_search_node)
EMPTY(nan_ndp_resp_timeout_process)

/* Beacon statistics */
void pm_beacon_offset_funcs_empty_init(void);
void pm_beacon_offset_funcs_init(void);
void pm_beacon_offset_funcs_init(void) { pm_beacon_offset_funcs_empty_init(); }

/* Log lines, thrown away unread like those of the table. */
#define QUIET(name) int name(const char *format, ...); \
    int name(const char *format, ...) { (void)format; return 0; }
QUIET(net80211_printf)
QUIET(phy_printf)
QUIET(pp_printf)
int puts(const char *s);
int puts(const char *s) { (void)s; return 0; }

const char *const WIFI_EVENT = "WIFI_EVENT";
/* ESP-NOW's, which nothing here starts. */
const uint8_t g_espnow_user_oui[3] = {0x18, 0xfe, 0x34};

#ifndef S3_SERVICES     /* the system has this name, and an ear for the driver's: svc/system.c */
void free(void *p);
void free(void *p) { vk_free(p); }
#endif

/* Names of stored settings, and there is no storage. */
int sprintf(char *to, const char *format, ...);
int sprintf(char *to, const char *format, ...)
{
    (void)format;
    *to = 0;
    return 0;
}

int hexstr2bin(const char *hex, uint8_t *to, size_t n);
int hexstr2bin(const char *hex, uint8_t *to, size_t n)
{
    for (size_t i = 0; i < 2 * n; ++i) {
        char c = hex[i];
        int v = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
        if (v < 0)
            return -1;
        to[i / 2] = (uint8_t)(i & 1 ? to[i / 2] << 4 | v : v);
    }
    return 0;
}

/* The rest of what it takes from a C library is in app_string.c and memory.c. */
char *strncpy(char *to, const char *from, size_t n);
char *strncpy(char *to, const char *from, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        to[i] = *from;
        if (*from)
            ++from;
    }
    return to;
}

/* For the supplicant of wpa/. Its assertions are about lengths of its own. */
void bzero(void *p, size_t n);
void bzero(void *p, size_t n) { memset(p, 0, n); }
_Noreturn void __assert_func(const char *file, int line, const char *function, const char *what);
_Noreturn void __assert_func(const char *file, int line, const char *function, const char *what)
{
    (void)file;
    (void)line;
    (void)function;
    (void)what;
    __builtin_trap();
}
