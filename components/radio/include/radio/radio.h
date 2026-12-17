/* Wi-Fi, the clock from the network, downloads and Bluetooth LE as a keyboard.
 *
 * One task on core 0 owns both radios. Every other task makes requests, which return at once, and
 * reads facts, which it copies into its own memory. Names of networks and devices are bytes from
 * strangers: not text, not terminated, possibly empty. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    RADIO_NAME_MAX = 32,
    WIFI_PASSWORD_MAX = 63,
    WIFI_KNOWN_MAX = 8,
    WIFI_FOUND_MAX = 32,
    BT_DEVICES_MAX = 4,
};

typedef struct {
    uint8_t length;
    uint8_t bytes[RADIO_NAME_MAX];
} radio_name_t;

typedef enum {
    RADIO_OFF,
    RADIO_SEARCHING,
    RADIO_CONNECTING,
    RADIO_ONLINE,
    RADIO_FAILED
} radio_state_t;

/* Why the last attempt failed. Bluetooth uses only the last three. */
typedef enum {
    RADIO_NO_NETWORK = 1,
    RADIO_WRONG_PASSWORD,
    RADIO_NO_ADDRESS,
    RADIO_NO_MEMORY,
    RADIO_NOT_ALLOWED,
    RADIO_FULL, /* Pairing refused: four devices are paired. The state stays what it was. */
} radio_reason_t;

typedef struct {
    bool wifi, bluetooth; /* The two switches in Settings. */
    bool clock;           /* See wifi_clock. */
    bool keep;            /* False reads nothing from flash and writes nothing to it, for tests. */
    /* Called after the facts changed, from any task and with a lock held: it must only wake
     * something. Both functions may be NULL. */
    void (*changed)(void);
    /* Called in the radio task while online, after the first setting of the clock in a day. It must
     * return at once: whatever it does, such as looking for a system update, runs in a task of its
     * own that holds Wi-Fi. */
    void (*daily)(void);
} radio_config_t;

/* Starts the task and reads the known networks and paired devices. */
void radio_start(const radio_config_t *config);

/* Whether the device is in use. The daily connection waits for it. */
void radio_awake(bool awake);

/* Wi-Fi */

typedef struct {
    radio_name_t name;
    uint8_t bars; /* 1 to 3. */
    bool locked;
} wifi_found_t;

typedef struct {
    uint32_t version; /* Zero before the first copy. */
    uint8_t state;    /* radio_state_t */
    uint8_t reason;   /* radio_reason_t, while the state is RADIO_FAILED. */
    uint8_t known_count, found_count;
    uint8_t joins;   /* How many wifi_join and wifi_connect have begun, so that the state of an
                      * earlier one is not taken for theirs. */
    char country[3]; /* Where the networks in reach say they are, such as "PL", or "". */
    int64_t synced;  /* When the clock was last set from the network, in UTC seconds, 0 never. */
    radio_name_t known[WIFI_KNOWN_MAX]; /* The last connected first. Online means the first. */
    wifi_found_t found[WIFI_FOUND_MAX]; /* From the last search, strongest first. */
} wifi_facts_t;

/* Copies the facts if they changed since `out` was filled, and says whether they did. Cheap enough
 * to call for every frame. */
bool wifi_facts(wifi_facts_t *out);

/* Counted. The first connects to the strongest known network, the last lets the radio go off 30 s
 * later. Every other request below also keeps it on for 30 s after it is done. */
void wifi_hold(void);
void wifi_release(void);

void wifi_allow(bool allowed);
void wifi_search(void);
/* Connects to a network the owner chose, found or hidden, and keeps it once it has an address.
 * An empty password means an open network. The password is wiped where it was. */
void wifi_join(const radio_name_t *name, char *password);
/* Stops a join that is under way, keeps nothing of it, and fails nothing. */
void wifi_stop_joining(void);
/* By name, because the list changes order. A name that is not known does nothing. */
void wifi_connect(const radio_name_t *known);
void wifi_forget(const radio_name_t *known);
/* Sets the clock now, connecting first if needed. */
void wifi_sync(void);
/* Whether the network sets the clock by itself: once a day, and at once after this is allowed. */
void wifi_clock(bool automatic);

/* Whether `need` bytes and the reserve that every radio leaves are free, as a radio asks before it
 * starts. A secure connection needs RADIO_NEED_TLS. */
enum { RADIO_NEED_TLS = 48 * 1024 };
bool radio_room(size_t need);

/* Downloads */

typedef enum {
    DOWNLOAD_DONE,
    DOWNLOAD_STOPPED,   /* The callback said so. */
    DOWNLOAD_NOT_FOUND, /* The server answered 404. */
    DOWNLOAD_TOO_LARGE,
    DOWNLOAD_TIMEOUT,
    DOWNLOAD_NO_MEMORY,
    DOWNLOAD_FAILED,
} download_result_t;

/* Gets a file over HTTPS, following redirects to HTTPS only, and hands it over in pieces. Returns
 * false from `piece` to stop. Runs in the caller's task, which needs 6 KB of stack for it, and only
 * while Wi-Fi is online. */
typedef bool download_piece_t(void *context, const uint8_t *bytes, size_t size);
download_result_t download(const char *url, uint32_t limit, uint32_t seconds,
                           download_piece_t *piece, void *context);

/* Bluetooth LE as a keyboard, a mouse and media keys */

typedef struct {
    uint32_t version;
    uint8_t state;  /* RADIO_OFF, RADIO_SEARCHING while waiting or pairing, RADIO_ONLINE, FAILED. */
    uint8_t reason; /* RADIO_NO_MEMORY or RADIO_NOT_ALLOWED, or RADIO_FULL after bt_pair. */
    uint8_t count;
    int8_t connected; /* Index in `devices`, or -1. */
    bool pairing;
    int32_t code; /* The six digits to type on the other device while pairing, -1 if none. */
    radio_name_t devices[BT_DEVICES_MAX];
} bt_facts_t;

bool bt_facts(bt_facts_t *out);

/* Counted, like the Wi-Fi ones. While held, the radio waits for a paired device. */
void bt_hold(void);
void bt_release(void);

void bt_allow(bool allowed);
void bt_pair(void);
void bt_stop_pairing(void);
void bt_forget(int device);

/* The battery level the other device may ask for, 0 to 100. */
void bt_battery(uint8_t percent);

/* Sends one input report to the connected device: 1 keyboard (modifiers, 0, six keys), 2 mouse
 * (buttons, x, y, wheel), 3 media keys (16 bits of usages). False when nothing is connected. */
bool bt_send(uint8_t report, const uint8_t *bytes, size_t size);
