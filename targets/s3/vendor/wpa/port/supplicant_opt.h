/* The switches of Espressif's wpa_supplicant, in the place of its own header
 * of this name and in front of every file of it. A station with WPA2 and WPA3
 * on P-256: no access point, enterprise login, WPS, DPP, fast transition or
 * Wi-Fi Aware, and no line for a log. */
#pragma once
#include "../../heap.h"
#include "../port.h"
#include "sdkconfig.h"

#define ESP_SUPPLICANT
#define ESP_PLATFORM
#define ESPRESSIF_USE
#define __ets__
#define IEEE8021X_EAPOL                 /* in these files only the cache of PMKs */
#define CONFIG_ECC
#define CONFIG_SHA256
#define CONFIG_IEEE80211W
#define CONFIG_WPA3_SAE
#define CONFIG_SAE_H2E

/* The driver's heap, and a comparison of MICs that takes the same time
 * wherever they differ. Upstream leaves both to the port. */
#define os_malloc vk_malloc
#define os_zalloc(size) vk_calloc(1, size)
#define os_calloc vk_calloc
#define os_realloc vk_realloc
#define os_free vk_free
#define os_memcmp_const wpa_differ
/* wpa.c moves unwrapped keys down by 8 octets with it. */
#define os_memcpy memmove

/* parts.c has one of this name, which the library calls. */
#define hexstr2bin wpa_hexstr2bin
/* hooks.c looks at the table of hooks before the library gets it, and takes
 * note when the access point is done with WPA2. */
#define esp_wifi_register_wpa_cb_internal wpa_register
#define esp_wifi_sta_disable_wpa2_authmode_internal wpa_no_more_wpa2
