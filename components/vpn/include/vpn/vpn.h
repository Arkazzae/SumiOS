#pragma once
#include <stdbool.h>

typedef enum {
    VPN_UNAVAILABLE, VPN_OFF, VPN_STARTING, VPN_LOGIN, VPN_CONNECTED, VPN_STOPPING,
    VPN_NO_WIFI, VPN_NO_MEMORY, VPN_AUTH_FAILED, VPN_ERROR, VPN_PORTAL
} vpn_state_t;

typedef struct {
    vpn_state_t state;
    char ip[16];
    char login_url[256]; /* Only while VPN_LOGIN. Never log, save or mirror this URL. */
    unsigned peers;
} vpn_status_t;

/* A snapshot and asynchronous requests. True means the request was accepted. */
void vpn_status(vpn_status_t *out);
bool vpn_connect(void);
bool vpn_disconnect(void);
bool vpn_forget(void);
/* Includes startup and shutdown, when the node still competes for Wi-Fi memory. */
bool vpn_busy(void);

/* Reserve the radio for Portal before its server starts, through complete shutdown. */
bool vpn_portal_hold(bool hold);
