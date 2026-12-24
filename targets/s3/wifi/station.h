/* An open, WPA2-PSK and WPA3-SAE 802.11 station as pure logic. It runs on
 * received frames, wifi_tick() and requests from the user. It has fixed
 * buffers, no heap and no wall clock. */
#pragma once
#include "ccmp.h"
#include "driver.h"
#include "eapol.h"
#include "frame.h"
#include "sae.h"
#include "../vendor/on.h"

/* Access points a scan keeps. 192 bytes each. A build whose only scans are
 * for one named network, as from manager.c, needs a few. The same value
 * in every file. */
#ifndef WIFI_SCAN_MAX
#define WIFI_SCAN_MAX 16
#endif
enum { WIFI_CHANNELS = 13 };

typedef enum {
    WIFI_IDLE,
    WIFI_DERIVING,        /* PBKDF2 for the PMK, spread over ticks */
    WIFI_SCANNING,
    WIFI_AUTHENTICATING,
    WIFI_ASSOCIATING,
    WIFI_HANDSHAKE,
    WIFI_CONNECTED,
    WIFI_WAITING,         /* backoff before the next attempt */
    WIFI_SAE,             /* the SAE handshake, instead of AUTHENTICATING */
} wifi_state_t;

typedef enum {
    WIFI_EVENT_SCAN_DONE,     /* detail: number of networks */
    WIFI_EVENT_CONNECTED,
    WIFI_EVENT_DISCONNECTED,  /* detail: reason code from the AP, or 0. After
                               * SAE the station is idle, see wifi_connect. */
    WIFI_EVENT_NOT_FOUND,
    WIFI_EVENT_UNSUPPORTED,   /* detail: WIFI_LEGACY and other problem bits */
    WIFI_EVENT_WRONG_PASSWORD,/* the AP never accepted message 2 or our SAE confirm */
    WIFI_EVENT_FAILED,        /* detail: the state that ran out of retries */
} wifi_event_t;

typedef struct {
    void *context;
    /* An Ethernet II frame for the IP stack. */
    void (*deliver)(void *context, const uint8_t *ether, unsigned size);
    void (*notify)(void *context, wifi_event_t event, unsigned detail);
} wifi_upper_t;

typedef struct {
    uint16_t channels;        /* bit n - 1 selects channel n */
    uint16_t dwell;           /* ms per channel, passive or active */
    uint16_t reply;           /* ms to wait for an auth or assoc response */
    uint16_t handshake;       /* ms to wait for each handshake message */
    uint16_t beacon_loss;     /* ms without a beacon before leaving */
    uint16_t backoff;         /* first backoff, doubled per failure */
    uint16_t backoff_max;
    uint16_t kdf_budget;      /* PBKDF2 iterations per tick */
    uint16_t sae_budget;      /* 32-bit multiply-adds per tick for SAE */
    uint16_t sae_reply;       /* ms to wait for an SAE commit or confirm */
    uint8_t tries;            /* auth and assoc transmissions */
    uint8_t attempts;         /* connection attempts before giving up */
    uint8_t handshakes;       /* rejected handshakes or confirms before WRONG_PASSWORD */
    bool active;              /* send a probe request on each channel */
} wifi_config_t;

extern const wifi_config_t wifi_default_config;

typedef struct {
    wifi_bss_t bss;
    uint8_t rsn_element[WIFI_RSN_MAX]; /* with SAE, RSNXE follows */
    uint8_t rsn_size, rsnx_size;
    int8_t rssi;
} wifi_seen_t;

#if S3_VENDOR_ON
/* Espressif's library is the station, on CPU1. This is what the manager sees of
 * it. The functions below are in vendor/air.c, and take what they need of the
 * configuration: `attempts`, `backoff` and a single channel. */
struct wifi_station {
    const wifi_driver_t *driver;
    wifi_upper_t upper;
    wifi_config_t config;
    wifi_state_t state;       /* IDLE, SCANNING for all of a join, WAITING, CONNECTED */
    uint8_t mac[6];
    uint8_t ssid[WIFI_SSID_MAX], ssid_size;
    char password[64];        /* until connected */
    bool strict;              /* WPA3 or nothing, for the next wifi_connect */
    bool only;                /* the network takes nothing but WPA3, once connected */
    uint8_t channel, attempts, handshakes;
    uint8_t why, reason;      /* of the last attempt: VS_ of vendor/wpa/join.h, and the library's */
    int8_t signal;
    uint32_t deadline, limit, backoff;
    wifi_seen_t target;
};
#else
struct wifi_station {
    const wifi_driver_t *driver;
    wifi_upper_t upper;
    wifi_config_t config;
    wifi_state_t state;
    uint8_t mac[6];
    uint8_t ssid[WIFI_SSID_MAX], ssid_size;
    char password[64];        /* until connected: SAE starts from it */
    uint8_t psk[32];          /* the PMK of WPA2 */
    bool scan_only, have_pmk, sent_m2, hw_pairwise, hw_group;
    uint8_t channel, tries, attempts, handshakes, group_id;
    uint8_t tokens;           /* anti-clogging tokens taken in this attempt */
    uint8_t queries;          /* SA Queries sent and not answered */
    int8_t signal;            /* of our access point now, -127 to 0 dBm, evened out */
    uint16_t query;           /* transaction of the first of them */
    uint16_t sequence, aid;
    uint32_t deadline, limit, backoff, last_beacon;
    wifi_seen_t seen[WIFI_SCAN_MAX];
    uint8_t seen_count;
    wifi_seen_t target;
    wifi_supplicant_t supplicant;
    wifi_key_t pairwise, group;
    uint8_t group_tk[16];     /* the GTK installed, in software or hardware */
    uint8_t frame[WIFI_FRAME_MAX];
    /* One after the other, never two at once. */
    union {
        wifi_pbkdf2_t kdf;    /* DERIVING */
        wifi_sae_t sae;       /* SAE and ASSOCIATING */
        uint8_t ether[WIFI_ETHER_MAX]; /* from the 4-way handshake on */
    };
};
_Static_assert(sizeof(wifi_sae_t) <= (WIFI_ETHER_MAX + 7) / 8 * 8, "SAE fits the Ethernet buffer");
#endif

void wifi_init(wifi_station_t *s, const wifi_driver_t *driver, const wifi_upper_t *upper,
               const wifi_config_t *config, const uint8_t mac[6]);
/* Scans once and reports WIFI_EVENT_SCAN_DONE. Results stay in s->seen. */
bool wifi_scan(wifi_station_t *s);
/* An empty or NULL passphrase joins an open network.
 *
 * With a passphrase, an access point that offers SAE is preferred to any
 * that offers only WPA2-PSK, and one that offers both is joined with SAE:
 * a failed SAE never falls back to PSK, because anybody can make it fail.
 *
 * The passphrase is wiped once connected. After WPA2 the station keeps the
 * PMK and joins again by itself when the link is lost. After SAE it has
 * nothing to do that with: it reports WIFI_EVENT_DISCONNECTED, is idle and
 * waits for the next wifi_connect. */
bool wifi_connect(wifi_station_t *s, const uint8_t *ssid, unsigned ssid_size, const char *pass);
void wifi_disconnect(wifi_station_t *s);
void wifi_tick(wifi_station_t *s);
/* Sends an Ethernet II frame from the IP stack. False if not connected. */
bool wifi_send(wifi_station_t *s, const uint8_t *ether, unsigned size);
/* Room for an Ethernet II frame inside the station, so that a caller needs
 * no buffer of its own: fill it and pass it to wifi_send, which builds the
 * 802.11 frame around the payload in place. wifi_receive, wifi_tick and
 * every other call into the station overwrite it. */
#if S3_VENDOR_ON
/* Here it is a slot of vendor/network.h, or NULL without a free one. */
uint8_t *wifi_buffer(wifi_station_t *s);
/* The link_reason_t of an attempt or a connection that ended. It says no more
 * than the library knows. For LINK_REFUSED `reason` is the number to show. */
uint8_t wifi_cause(const wifi_station_t *s);
/* An access point that wifi_scan heard, from inside poll(). In manager.c. */
void s3_wifi_heard(const wifi_bss_t *b, const char country[2], int rssi);
#else
static inline uint8_t *wifi_buffer(wifi_station_t *s)
{
    return s->frame + WIFI_HEADER + 8 - 14;
}
#endif
