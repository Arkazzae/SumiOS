/* The web portal at sumi.local on the device: the server, its switch and what the system tells it.
 *
 * The system calls these; the portal never calls into the system except through portal_port_t, so
 * the two components do not depend on each other both ways. All of it is for the device only. */
#pragma once

#include "portal/settings.h"
#include "portal/store.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const uint8_t *owner;
    char *body;
    char ticket[17];
    const void *reply;
    void *memory;
    void (*release)(void *);
} portal_service_t;

/* What the portal needs of the system, given once. */
typedef struct {
    /* A key from the browser, as the keyboard would give it. */
    void (*key)(uint16_t code, uint8_t held, uint8_t kind);
    /* Wakes the screen task, after the facts changed or when the live screen wants a picture. */
    void (*wake)(void);
    int (*service)(portal_service_t *);
    void (*service_tick)(bool stopping);
    int (*credential)(const char *, char *, size_t);
    /* The card, shared with the app and the player under one lock. card_enter takes the lock and
     * returns true with the card mounted; false means no card, and the lock is not held. */
    bool (*card_enter)(void);
    void (*card_leave)(void);
    /* Keeps the card mounted between the portal's requests while it is on. */
    void (*card_hold)(bool on);
    /* What lies at `path` on the card was written, removed or moved, and the lock is let go. */
    void (*card_changed)(const char *path);
    bool (*vpn_hold)(bool hold);
    portal_result_t (*shop)(portal_store_request_t *request);
    portal_result_t (*settings)(portal_settings_t *request);
    const char *(*city_name)(const char *, int);
} portal_port_t;

/* As link_portal_t in shell/link.h, which the system copies it into. */
typedef enum { PORTAL_OFF, PORTAL_STARTING, PORTAL_ON, PORTAL_FAILED } portal_state_t;
typedef enum {
    PORTAL_NO_WIFI,
    PORTAL_WIFI_OFF,
    PORTAL_NO_MEMORY,
    PORTAL_NOT_STARTED,
#ifdef SUMIOS_USB_PORTAL
    PORTAL_USB_DISCONNECTED,
#endif
} portal_why_t;

enum { PORTAL_HOST_MAX = 15 };

typedef struct {
    uint32_t version; /* Changes with every change of the rest. */
    uint8_t state, why;
    bool https;
#ifdef SUMIOS_USB_PORTAL
    bool usb;
#endif
    uint32_t address;
    char code[7];
    char host[PORTAL_HOST_MAX + 1]; /* The mDNS name it holds, or empty. */
} portal_facts_t;

void portal_init(const portal_port_t *port);

/* The switch in Settings. Turning it on takes the memory, starts the server and holds Wi-Fi, so call
 * it only where no app is open. Off stops everything and gives it all back. */
void portal_switch(bool on);
#ifdef SUMIOS_USB_PORTAL
/* Start the same local Portal on the USB Ethernet link only. Either switch can stop it. */
void portal_switch_usb(bool on);
/* Already stopping, even if the sockets and USB PHY are still being released. */
bool portal_stopping(void);
#endif

/* Copies the facts if they changed since `out` was filled. */
bool portal_facts(portal_facts_t *out);

/* What the status of the contract shows, told by the screen task when it changes. Strings are
 * copied; the name of a network is bytes. */
typedef struct {
    const char *version;
    const char *language; /* "pl" or "en". */
    int16_t zone;         /* Minutes from UTC to local time. */
    uint8_t battery;
    bool online;
    uint8_t bars;
    const uint8_t *wifi; /* The name of the network, `wifi_size` bytes. */
    uint8_t wifi_size;
    const char *app_id, *app_name; /* NULL on home and system screens. */
} portal_status_t;

void portal_tell(const portal_status_t *status);
