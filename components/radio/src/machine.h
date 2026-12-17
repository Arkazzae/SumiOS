/* Wi-Fi without the radio: what to do next, from requests, what the driver saw, and the time.
 * Times are microseconds from any fixed start, as esp_timer gives them. */
#pragma once

#include "radio/radio.h"

#define WIFI_LINGER_US (30 * 1000000LL)    /* On after the last release. */
#define WIFI_STEP_US   (10 * 1000000LL)    /* For one step of connecting, a search or the time. */
#define WIFI_DAY_US    (86400 * 1000000LL) /* Between two settings of the clock. */
#define WIFI_RETRY_US  (3600 * 1000000LL)  /* Between two daily attempts that failed. */

/* A known network. The list of them is stored as it is, so it only grows at its end. */
typedef struct {
    radio_name_t name;
    char password[WIFI_PASSWORD_MAX + 1];
    uint8_t channel; /* Where it was last connected, 0 when not known. */
    uint8_t bssid[6];
} wifi_network_t;

enum { WIFI_FORMAT = 1 };

typedef struct {
    uint8_t format, count;
    wifi_network_t list[WIFI_KNOWN_MAX];
} wifi_known_t;

/* One access point from a search. */
typedef struct {
    radio_name_t name;
    int8_t rssi;
    uint8_t channel;
    uint8_t bssid[6];
    bool locked;
    char country[2]; /* As the beacon has it, zeros when it says nothing. */
} wifi_seen_t;

typedef enum {
    /* Requests. */
    WIFI_HOLD,
    WIFI_RELEASE,
    WIFI_ALLOW, /* `value` 1 allows, 0 forbids. */
    WIFI_AWAKE, /* `value` 1 in use, 0 not. */
    WIFI_SEARCH,
    WIFI_JOIN,    /* `network`, without channel. */
    WIFI_CONNECT, /* The known network with the name in `network`. */
    WIFI_FORGET,
    WIFI_STOP_JOINING,
    WIFI_SYNC,
    WIFI_CLOCK, /* `value` 1 sets the clock once a day, 0 only on request. */
    WIFI_TICK,  /* Only time has passed. */
    /* What the driver saw. */
    WIFI_STARTED,
    WIFI_NO_MEMORY,
    WIFI_SEARCHED,   /* After wifi_seen for each access point. */
    WIFI_ASSOCIATED, /* `network` has the channel and the BSSID. */
    WIFI_ADDRESSED,
    WIFI_DROPPED, /* `value` is a wifi_drop_t. */
    WIFI_SYNCED,  /* `utc` is the time that was set. */
    WIFI_UNSYNCED,
} wifi_input_t;

typedef enum { WIFI_DROP_OTHER, WIFI_DROP_PASSWORD, WIFI_DROP_ABSENT } wifi_drop_t;

typedef struct {
    uint8_t type; /* wifi_input_t */
    uint8_t value;
    int64_t utc;
    wifi_network_t network;
} radio_event_t;

/* What the driver does, in this order. CONNECT goes to `target`, by channel and BSSID if the
 * channel is not 0. STORE writes `known`. DAILY says that the clock has been set for the day. */
enum {
    WIFI_DO_STORE = 1,
    WIFI_DO_STOP = 2,
    WIFI_DO_START = 4,
    WIFI_DO_DISCONNECT = 8,
    WIFI_DO_SEARCH = 16,
    WIFI_DO_CONNECT = 32,
    WIFI_DO_SYNC = 64,
    WIFI_DO_DAILY = 128,
};

typedef enum {
    PHASE_OFF,
    PHASE_IDLE, /* On, not connected, nothing under way. */
    PHASE_FAST, /* Connecting where the first known network was last time. */
    PHASE_SEARCH,
    PHASE_JOIN,    /* Connecting to `target` after a search or a request. */
    PHASE_ADDRESS, /* Associated, waiting for an address. */
    PHASE_ONLINE,
} wifi_phase_t;

typedef struct {
    wifi_known_t known;
    wifi_found_t found[WIFI_FOUND_MAX];
    int8_t rssi[WIFI_FOUND_MAX];
    wifi_network_t target, joining;
    int8_t best; /* The strongest known network in the last search, -1 for none, */
    int8_t best_rssi;
    uint8_t best_channel, best_bssid[6]; /* and where it was. */
    char country[2];
    uint8_t phase, reason, holders, jobs, found_count, joins;
    bool allowed, awake, automatic, failed, starting, searching, syncing, synced_here, fast_tried;
    bool country_mixed, fresh_search, changed;
    int64_t deadline, linger_end, sync_due, tried, sync_deadline, synced;
    uint32_t version;
} wifi_machine_t;

/* `m->known` holds `known_size` bytes of anything read from flash, and is checked. `synced` is when
 * the clock was last set, in UTC seconds, and `sync_in` how long until it is due again, 0 when the
 * clock is unknown. The clock is set automatically until WIFI_CLOCK says otherwise. */
void wifi_machine_start(wifi_machine_t *m, size_t known_size, bool allowed, int64_t synced,
                        int64_t sync_in, int64_t now);

/* One access point of the search that ends with WIFI_SEARCHED. */
void wifi_machine_seen(wifi_machine_t *m, const wifi_seen_t *ap);

/* Returns WIFI_DO_ bits. */
unsigned wifi_machine_step(wifi_machine_t *m, const radio_event_t *e, int64_t now);

/* When to send WIFI_TICK at the latest, INT64_MAX for never. */
int64_t wifi_machine_due(const wifi_machine_t *m);

void wifi_machine_facts(const wifi_machine_t *m, wifi_facts_t *out);

/* Drops whatever in `k` is not a valid network. Returns how many are left. */
int wifi_known_check(wifi_known_t *k);

/* 1 to 3 bars for a signal in dBm. */
uint8_t wifi_bars(int rssi);
