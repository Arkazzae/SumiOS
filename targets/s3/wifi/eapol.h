/* WPA2-PSK supplicant: the EAPOL-Key 4-way and group key handshakes of
 * IEEE 802.11-2020 12.7.6 and 12.7.7, key descriptor version 2
 * (HMAC-SHA1-128 MIC, AES key wrap). The PMK comes from the caller. */
#pragma once
#include "crypto.h"
#include <stdbool.h>
#include <stdint.h>

enum {
    WIFI_EAPOL_TYPE = 0x888e,
    WIFI_EAPOL_HEADER = 4,
    WIFI_KEY_FIXED = 95,      /* descriptor type to key data length */
    WIFI_KEY_DATA_MAX = 256,
    WIFI_EAPOL_MAX = WIFI_EAPOL_HEADER + WIFI_KEY_FIXED + WIFI_KEY_DATA_MAX,
    WIFI_RSN_MAX = 64,
};

/* Key information bits. */
enum {
    WIFI_KEY_VERSION = 7,
    WIFI_KEY_PAIRWISE = 1 << 3,
    WIFI_KEY_INSTALL = 1 << 6,
    WIFI_KEY_ACK = 1 << 7,
    WIFI_KEY_MIC = 1 << 8,
    WIFI_KEY_SECURE = 1 << 9,
    WIFI_KEY_ERROR = 1 << 10,
    WIFI_KEY_REQUEST = 1 << 11,
    WIFI_KEY_ENCRYPTED = 1 << 12,
};

typedef enum {
    WIFI_EAPOL_IGNORED,   /* malformed, replayed, wrong MIC or out of order */
    WIFI_EAPOL_REPLY,     /* send `out`, nothing to install (message 2) */
    WIFI_EAPOL_PAIRWISE,  /* send message 4, install the PTK, and the GTK unless in use */
    WIFI_EAPOL_AGAIN,     /* send message 4 again; keys are already installed */
    WIFI_EAPOL_GROUP,     /* send group message 2, then install the GTK */
    WIFI_EAPOL_MISMATCH,  /* message 3 RSN element differs from the beacon: leave */
} wifi_eapol_result_t;

typedef struct {
    uint8_t pmk[32], anonce[32], snonce[32];
    uint8_t ptk[48];      /* KCK, KEK, TK in use */
    uint8_t tptk[48];     /* derived from the latest message 1 */
    uint8_t gtk[32], gtk_rsc[6];
    uint8_t aa[6], spa[6];
    uint8_t ap_rsn[WIFI_RSN_MAX];
    uint8_t ap_rsn_size, gtk_size, gtk_id, version;
    uint64_t replay;      /* last counter of a frame whose MIC verified */
    bool replay_valid, anonce_valid, installed, gtk_valid;
    uint8_t installed_tk[16];
} wifi_supplicant_t;

/* Starts a new association. `ap_rsn` is the whole RSN element from the
 * beacon or probe response. `snonce` must be 32 fresh random octets. */
void wifi_supplicant_begin(wifi_supplicant_t *s, const uint8_t pmk[32], const uint8_t aa[6],
                           const uint8_t spa[6], const uint8_t *ap_rsn, unsigned ap_rsn_size,
                           const uint8_t snonce[32]);

/* Handles one EAPOL frame (from the EAPOL header on). A reply, if any, is
 * written to `out` and its size to `*out_size`. */
wifi_eapol_result_t wifi_eapol_input(wifi_supplicant_t *s, const uint8_t *in, unsigned size,
                                     uint8_t *out, unsigned room, unsigned *out_size);

/* 12.7.1.3: PTK = PRF-384(PMK, "Pairwise key expansion", Min(AA, SPA) ||
 * Max(AA, SPA) || Min(ANonce, SNonce) || Max(ANonce, SNonce)). */
void wifi_ptk(const uint8_t pmk[32], const uint8_t aa[6], const uint8_t spa[6],
              const uint8_t anonce[32], const uint8_t snonce[32], uint8_t ptk[48]);
