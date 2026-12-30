/* A Bluetooth LE peripheral host for a keyboard, a mouse and media keys:
 * L2CAP, ATT, GATT with HID over GATT, the Security Manager and the GAP
 * peripheral role. One connection, four bonds, static memory, one task.
 *
 * The controller sits behind controller.h. The rest of the system gives
 * time, random numbers and one stored record through ble_system_t. */
#pragma once
#include "controller.h"
#include "p256.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    BLE_BONDS = 4,
    BLE_MTU = 247,             /* Our ATT_MTU: one 251-octet LL payload. */
    BLE_PDU = BLE_MTU + 4,     /* The longest L2CAP PDU we receive. */
    BLE_QUEUE = 1024,          /* Octets of L2CAP PDUs waiting for the controller. */
    BLE_RECORD = 512,          /* The stored record, at most. */
};

typedef struct {
    void *context;
    /* Monotonic milliseconds; only differences are used. */
    uint32_t (*milliseconds)(void *context);
    /* Cryptographically random octets. False on failure. */
    bool (*random)(void *context, uint8_t *out, unsigned size);
    /* The one stored record: our identity and the bonds. load returns its
     * size, 0 if there is none. save returns false if it was not kept. */
    size_t (*load)(void *context, uint8_t *data, size_t capacity);
    bool (*save)(void *context, const uint8_t *data, size_t size);
    /* Optional: the facts changed. Must only wake something. */
    void (*changed)(void *context);
} ble_system_t;

typedef enum {
    BLE_OFF,
    BLE_ADVERTISING, /* Waiting for a bonded host, or for a new one while pairing. */
    BLE_CONNECTED,   /* A link without an authenticated, bonded encryption yet. */
    BLE_ONLINE,      /* Reports flow. */
} ble_state_t;

typedef enum {
    BLE_FAILED_NONE,
    BLE_FAILED_RANDOM,  /* The random source failed. */
    BLE_FAILED_STORE,   /* A new bond could not be saved, so it was dropped. */
    BLE_FAILED_PAIRING, /* The last pairing attempt failed. */
} ble_failure_t;

typedef struct {
    uint8_t type, address[6];
} ble_address_t;

typedef struct {
    uint32_t version;  /* Changes whenever anything below changes. */
    uint8_t state;     /* ble_state_t */
    uint8_t failure;   /* ble_failure_t */
    bool pairing;      /* The pairing window is open. */
    bool full;         /* ble_pair was refused: four devices are paired. */
    int32_t code;      /* Six digits to type on the other device, -1 if none. */
    uint8_t count;     /* Bonds. */
    int8_t connected;  /* Index of the bond online, -1 if none. */
    uint8_t leds;      /* Keyboard LEDs from the host: bit 0 Num Lock, 1 Caps, 2 Scroll. */
    uint8_t battery;
    bool suspended;    /* The host wrote Suspend to the HID control point. */
    ble_address_t devices[BLE_BONDS]; /* Identity addresses of the bonds. */
} ble_facts_t;

/* Internal state follows. Use only the functions below. */

typedef struct {
    ble_address_t peer;
    uint8_t flags; /* BLE_BOND_* */
    uint8_t key_size;
    uint8_t ltk[16], rand[8];
    uint16_t ediv;
    uint8_t irk[16], csrk[16];
    uint16_t cccd; /* Two bits for each configuration descriptor. */
    uint8_t hash[16]; /* The database hash this host last saw. */
} ble_bond_t;

typedef struct {
    uint8_t state, method;
    bool secure;   /* LE Secure Connections, else legacy. */
    uint8_t work;  /* P-256 work for ble_poll: 0 none, else its step. */
    uint8_t round; /* Passkey bit, 0 to 19. */
    uint8_t preq[7], pres[7];
    uint8_t initiator_keys, responder_keys, expected;
    uint32_t passkey, deadline;
    uint8_t secret[32], ours[64], theirs[64]; /* P-256, big-endian. */
    uint8_t dhkey[32], mackey[16], key[16];   /* key: STK or LTK. */
    uint8_t confirm[16], ours_random[16], theirs_random[16];
    uint8_t a[7], b[7]; /* Initiator and responder addresses with types. */
    ble_bond_t bond;    /* Collected keys. */
    ble_p256_job_t job; /* Our key pair or the DHKey, a step per poll. */
} ble_smp_t;

typedef struct {
    bool up, encrypted, authenticated, online, update_asked, sc_pending;
    bool indicating, closing, pairing_key;
    uint8_t key_size;
    int8_t bond;  /* Index of the matching bond, or -1. */
    uint16_t handle, mtu;
    uint8_t peer_type, peer[6]; /* As sent over the air. */
    ble_address_t identity;
    uint16_t interval, latency, timeout;
    uint16_t cccd;
    uint8_t signal_id;
    uint32_t since, indicated, online_at;
    uint32_t rx_have, rx_want; /* rx_want can exceed BLE_PDU; then rx_drop. */
    bool rx_drop;
    uint8_t rx[BLE_PDU];
} ble_link_t;

struct ble_host {
    const ble_controller_t *controller;
    const ble_system_t *system;
    bool ready, on, pairing, full, advertising, fast;
    uint8_t failure;
    int32_t code;
    uint32_t version, advertising_since;
    uint8_t battery, leds, protocol_mode;
    bool suspended;
    ble_address_t identity;
    uint8_t irk[16], hash[16];
    uint8_t count;
    ble_bond_t bonds[BLE_BONDS];
    uint8_t failures; /* Consecutive failed pairing attempts. */
    uint32_t refusals; /* Pairings refused or broken off, and the last one: */
    uint8_t refusal;   /* the reason of Vol 3 Part H 3.5.5, or 0 for none in time, */
    bool theirs;       /* and whether the other device gave it. */
    uint32_t retry_at;
    uint8_t reports[3][8];
    ble_link_t link;
    ble_smp_t smp;
    uint16_t queued, sent; /* Octets queued; octets of the first PDU sent. */
    uint8_t in_flight;
    uint8_t queue[BLE_QUEUE];
};

/* Reads the stored record. The first start draws a static random
 * identity address and an IRK and saves them. False if that fails. */
bool ble_init(ble_host_t *host, const ble_controller_t *controller, const ble_system_t *system);
/* Advertise and accept bonded hosts. Off ends the link and advertising. */
bool ble_on(ble_host_t *host);
void ble_off(ble_host_t *host);
/* Opens the pairing window: advertising becomes discoverable and the
 * current link ends. Refused (facts.full) when four devices are paired. */
bool ble_pair(ble_host_t *host);
void ble_stop_pairing(ble_host_t *host);
/* Removes bond `index`, ending its link if it is connected. */
bool ble_forget(ble_host_t *host, unsigned index);
/* Input report 1 keyboard (8 octets), 2 mouse (4) or 3 media (2), the
 * same bytes as USB. False when not online, not subscribed or busy. A
 * release (all zero) may use space kept back for it. */
bool ble_send(ble_host_t *host, unsigned report, const uint8_t *bytes, size_t size);
/* Takes back reports that the controller does not have yet. Keep releases
 * when the keyboard has already closed and cannot send another. */
void ble_drop(ble_host_t *host, bool keep_releases);
/* Battery level, 0 to 100, notified to a subscribed host on change. */
void ble_battery(ble_host_t *host, unsigned percent);
void ble_facts(const ble_host_t *host, ble_facts_t *out);
/* Timers and deferred P-256 work. Returns milliseconds until it wants to
 * run again: 0 for at once, UINT32_MAX for no timer. */
uint32_t ble_poll(ble_host_t *host);
