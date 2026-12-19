#pragma once
#include <stdbool.h>

typedef enum {
    VPN_UNAVAILABLE, VPN_OFF, VPN_STARTING, VPN_LOGIN, VPN_CONNECTED, VPN_STOPPING,
    VPN_NO_WIFI, VPN_NO_MEMORY, VPN_AUTH_FAILED, VPN_ERROR, VPN_PORTAL,
    VPN_NO_PROFILE, VPN_INVALID_PROFILE, VPN_UNSUPPORTED, VPN_DNS_FAILED, VPN_TIMEOUT
} vpn_state_t;

typedef enum { VPN_TAILSCALE, VPN_WIREGUARD, VPN_OPENVPN } vpn_mode_t;

typedef struct {
    vpn_state_t state;
    char ip[16];
    char login_url[256]; /* Only while VPN_LOGIN. Never log, save or mirror this URL. */
    unsigned peers;
} vpn_status_t;

/* A snapshot and asynchronous requests. True means the request was accepted. */
void vpn_status(vpn_status_t *out);
bool vpn_connect(void); /* Legacy shorthand for Tailscale. */
bool vpn_start(vpn_mode_t mode);
vpn_mode_t vpn_mode(void);
bool vpn_disconnect(void);
bool vpn_forget(void);
/* Includes startup and shutdown, when the node still competes for Wi-Fi memory. */
bool vpn_busy(void);

/* Reserve the radio for Portal before its server starts, through complete shutdown. */
bool vpn_portal_hold(bool hold);

/* Private system callback for fixed SD paths. No profile contents enter the app ABI.
 * On success returns the number of bytes, or zero when missing and -1 when invalid. */
int vpn_read_profile(vpn_mode_t mode, char *out, unsigned limit);
