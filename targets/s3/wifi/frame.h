/* IEEE 802.11-2020 MAC frames for a WPA2-PSK and WPA3-SAE station: management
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
    WIFI_ACTION = 0xd0,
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
    WIFI_SUITE_PSK_FT = 0x000fac04,     /* the next ones are only told apart */
    WIFI_SUITE_PSK_SHA256 = 0x000fac06,
    WIFI_SUITE_SAE = 0x000fac08,
    WIFI_SUITE_SAE_FT = 0x000fac09,
    WIFI_SUITE_SAE_EXT = 0x000fac18,
    WIFI_SUITE_SAE_EXT_FT = 0x000fac19,
    WIFI_SUITE_BIP = 0x000fac06,    /* BIP-CMAC-128, for group management frames */
};

/* Status codes of authentication, table 9-50. */
enum {
    WIFI_STATUS_ALGORITHM = 13,     /* authentication algorithm not supported */
    WIFI_STATUS_CHALLENGE = 15,     /* the confirm was wrong */
    WIFI_STATUS_TOKEN = 76,         /* anti-clogging token required */
    WIFI_STATUS_GROUP = 77,         /* finite cyclic group not supported */
    WIFI_STATUS_H2E = 126,          /* SAE with hash-to-element */
};

enum {
    WIFI_CAP_ESS = 0x0001,
    WIFI_CAP_PRIVACY = 0x0010,
    WIFI_RSN_MFPR = 0x0040,
    WIFI_RSN_MFPC = 0x0080,
};

typedef enum { WIFI_OPEN, WIFI_WPA2_PSK, WIFI_WPA3_SAE, WIFI_UNSUPPORTED } wifi_security_t;

/* Why a network was refused. Several may apply. */
enum {
    WIFI_LEGACY = 1,       /* WEP or WPA1: privacy without an RSN element */
    WIFI_WPA3 = 2,         /* SAE without the protection it must come with */
    WIFI_ENTERPRISE = 4,   /* no PSK AKM, 802.1X or another AKM */
    WIFI_CIPHER = 8,       /* no CCMP pairwise cipher or a group cipher other than CCMP */
    WIFI_MFP_REQUIRED = 16,/* required, but not with SAE */
    WIFI_BAD_RSN = 32,     /* malformed or unknown RSN element version */
};

typedef struct {
    uint16_t version, capabilities;
    uint32_t group;
    uint32_t pairwise[WIFI_SUITES_MAX], akm[WIFI_SUITES_MAX];
    uint8_t pairwise_count, akm_count;
    bool ccmp, psk, sae, group_ccmp, bip;
} wifi_rsn_t;

typedef struct {
    uint8_t bssid[6], ssid[WIFI_SSID_MAX], rates[WIFI_RATES_MAX];
    uint8_t ssid_size, rate_count, channel;
    uint16_t capability, interval;
    bool has_rsn, wpa1;
    bool h2e, h2e_only;     /* SAE hash-to-element: known, and required */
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
/* An SAE commit (transaction 1) or confirm (2). `body` follows the status.
 * It may lie inside `out`. */
unsigned wifi_build_sae(uint8_t *out, unsigned room, const uint8_t mac[6], const uint8_t bssid[6],
                        unsigned transaction, unsigned status, const uint8_t *body, unsigned size,
                        uint16_t sequence);
/* The elements of ours for an SAE network: RSN with SAE, the PMKID,
 * management protection capable and required, BIP, and with `h2e` the RSN
 * extension. They go into the association request and into message 2. */
enum { WIFI_SAE_ELEMENTS = 47 };
unsigned wifi_sae_elements(uint8_t out[WIFI_SAE_ELEMENTS], const uint8_t pmkid[16], bool h2e);
/* `pmkid` is needed for an SAE network only. */
unsigned wifi_build_assoc(uint8_t *out, unsigned room, const uint8_t mac[6], const wifi_bss_t *bss,
                          const uint8_t *pmkid, uint16_t sequence);
unsigned wifi_build_deauth(uint8_t *out, unsigned room, const uint8_t mac[6], const uint8_t bssid[6],
                           unsigned reason, uint16_t sequence);
/* SA Query (9.6.9): action 0 asks, 1 answers. */
enum { WIFI_CATEGORY_SA_QUERY = 8, WIFI_SA_QUERY_REQUEST = 0, WIFI_SA_QUERY_RESPONSE = 1 };
unsigned wifi_build_sa_query(uint8_t *out, unsigned room, const uint8_t mac[6],
                             const uint8_t bssid[6], unsigned action, unsigned id,
                             uint16_t sequence);

/* Data frames between station and access point. wifi_from_ether makes a
 * to-DS frame with LLC/SNAP; `ether` may lie inside `out`. wifi_to_ether
 * takes a parsed from-DS data frame whose body is plaintext and writes
 * Ethernet II. */
unsigned wifi_from_ether(uint8_t *out, unsigned room, const uint8_t bssid[6],
                         const uint8_t *ether, unsigned size, uint16_t sequence);
unsigned wifi_to_ether(const wifi_header_t *h, const uint8_t *body, unsigned size, uint8_t *out,
                       unsigned room);
