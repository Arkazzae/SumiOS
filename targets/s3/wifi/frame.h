/* IEEE 802.11-2020 MAC frames for a WPA2-PSK station: management
 * frames in clause 9.3.3, elements in 9.4.2 and data frames in 9.3.2.
 * Every parser takes a length and never reads past it. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    WIFI_SSID_MAX = 32,
    WIFI_RATES_MAX = 16,
    WIFI_SUITES_MAX = 4,
    WIFI_HEADER = 24,
    WIFI_MTU = 1500,
    WIFI_ETHER_MAX = 14 + WIFI_MTU,
    /* QoS header with HT control, CCMP header, LLC/SNAP, MTU and MIC. */
    WIFI_FRAME_MAX = 30 + 8 + 8 + WIFI_MTU + 8,
};

/* Frame control, first octet: type in bits 2-3, subtype in bits 4-7. */
enum {
    WIFI_ASSOC_REQUEST = 0x00,
    WIFI_ASSOC_RESPONSE = 0x10,
    WIFI_PROBE_REQUEST = 0x40,
    WIFI_PROBE_RESPONSE = 0x50,
    WIFI_BEACON = 0x80,
    WIFI_DISASSOC = 0xa0,
    WIFI_AUTH = 0xb0,
    WIFI_DEAUTH = 0xc0,
    WIFI_DATA = 0x08,
    WIFI_QOS_DATA = 0x88,
};

/* Second octet of frame control. */
enum {
    WIFI_TO_DS = 0x01,
    WIFI_FROM_DS = 0x02,
    WIFI_MORE_FRAGMENTS = 0x04,
    WIFI_RETRY = 0x08,
    WIFI_POWER = 0x10,
    WIFI_MORE_DATA = 0x20,
    WIFI_PROTECTED = 0x40,
    WIFI_ORDER = 0x80,
};

/* Cipher and AKM suites as OUI << 8 | type. */
enum {
    WIFI_SUITE_TKIP = 0x000fac02,
    WIFI_SUITE_CCMP = 0x000fac04,
    WIFI_SUITE_8021X = 0x000fac01,
    WIFI_SUITE_PSK = 0x000fac02,
    WIFI_SUITE_SAE = 0x000fac08,
};

enum {
    WIFI_CAP_ESS = 0x0001,
    WIFI_CAP_PRIVACY = 0x0010,
    WIFI_RSN_MFPR = 0x0040,
    WIFI_RSN_MFPC = 0x0080,
};

typedef enum { WIFI_OPEN, WIFI_WPA2_PSK, WIFI_UNSUPPORTED } wifi_security_t;

/* Why a network was refused. Several may apply. */
enum {
    WIFI_LEGACY = 1,       /* WEP or WPA1: privacy without an RSN element */
    WIFI_WPA3 = 2,         /* SAE only, or SAE with management protection required */
    WIFI_ENTERPRISE = 4,   /* no PSK AKM, 802.1X or another AKM */
    WIFI_CIPHER = 8,       /* no CCMP pairwise cipher or a group cipher other than CCMP */
    WIFI_MFP_REQUIRED = 16,/* management frame protection required */
    WIFI_BAD_RSN = 32,     /* malformed or unknown RSN element version */
};

typedef struct {
    uint16_t version, capabilities;
    uint32_t group;
    uint32_t pairwise[WIFI_SUITES_MAX], akm[WIFI_SUITES_MAX];
    uint8_t pairwise_count, akm_count;
    bool ccmp, psk, sae, group_ccmp;
} wifi_rsn_t;

typedef struct {
    uint8_t bssid[6], ssid[WIFI_SSID_MAX], rates[WIFI_RATES_MAX];
    uint8_t ssid_size, rate_count, channel;
    uint16_t capability, interval;
    bool has_rsn, wpa1;
    wifi_rsn_t rsn;
    wifi_security_t security;
    uint8_t problems;
} wifi_bss_t;

/* A parsed MAC header. `body` points into the caller's frame. */
typedef struct {
    uint8_t kind, flags, tid, qos;
    uint8_t a1[6], a2[6], a3[6];
    uint16_t sequence;
    unsigned header;
    const uint8_t *body;
    unsigned size;
} wifi_header_t;

bool wifi_parse_header(const uint8_t *frame, unsigned size, wifi_header_t *h);
bool wifi_parse_rsn(const uint8_t *element, unsigned size, wifi_rsn_t *rsn);
bool wifi_parse_bss(const uint8_t *frame, unsigned size, wifi_bss_t *bss);
void wifi_classify(wifi_bss_t *bss);

/* Body fields of authentication, association response and
 * deauthentication or disassociation. False if the frame is short. */
bool wifi_parse_auth(const wifi_header_t *h, unsigned *algorithm, unsigned *sequence,
                     unsigned *status);
bool wifi_parse_assoc(const wifi_header_t *h, unsigned *status, unsigned *aid);
bool wifi_parse_reason(const wifi_header_t *h, unsigned *reason);

/* The station's RSN element: CCMP, CCMP, PSK, no capabilities. */
extern const uint8_t wifi_rsn_element[22];

/* Builders return the frame length, or 0 if `room` is too small. */
unsigned wifi_build_probe(uint8_t *out, unsigned room, const uint8_t mac[6], const uint8_t *ssid,
                          unsigned ssid_size, uint16_t sequence);
unsigned wifi_build_auth(uint8_t *out, unsigned room, const uint8_t mac[6], const uint8_t bssid[6],
                         uint16_t sequence);
unsigned wifi_build_assoc(uint8_t *out, unsigned room, const uint8_t mac[6], const wifi_bss_t *bss,
                          uint16_t sequence);
unsigned wifi_build_deauth(uint8_t *out, unsigned room, const uint8_t mac[6], const uint8_t bssid[6],
                           unsigned reason, uint16_t sequence);

/* Data frames between station and access point. wifi_from_ether makes a
 * to-DS frame with LLC/SNAP; `ether` may lie inside `out`. wifi_to_ether
 * takes a parsed from-DS data frame whose body is plaintext and writes
 * Ethernet II. */
unsigned wifi_from_ether(uint8_t *out, unsigned room, const uint8_t bssid[6],
                         const uint8_t *ether, unsigned size, uint16_t sequence);
unsigned wifi_to_ether(const wifi_header_t *h, const uint8_t *body, unsigned size, uint8_t *out,
                       unsigned room);
