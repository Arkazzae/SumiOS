/* Only for the app vpn, on a system built with VPN. For any other id the state is
 * OS_VPN_UNAVAILABLE and every request returns false. */
#pragma once
#include <stdbool.h>

typedef enum {
    OS_VPN_UNAVAILABLE, OS_VPN_OFF, OS_VPN_STARTING, OS_VPN_LOGIN, OS_VPN_CONNECTED, OS_VPN_STOPPING,
    OS_VPN_NO_WIFI, OS_VPN_NO_MEMORY, OS_VPN_AUTH_FAILED, OS_VPN_ERROR, OS_VPN_PORTAL,
    OS_VPN_NO_PROFILE, OS_VPN_INVALID_PROFILE, OS_VPN_UNSUPPORTED, OS_VPN_DNS_FAILED, OS_VPN_TIMEOUT
} os_vpn_state_t;

typedef enum { OS_VPN_TAILSCALE, OS_VPN_WIREGUARD, OS_VPN_OPENVPN } os_vpn_mode_t;

typedef struct {
    os_vpn_state_t state;
    char ip[16];
    char login_url[256]; /* Only while OS_VPN_LOGIN. Never log, save or mirror this URL. */
    unsigned peers;
} os_vpn_status_t;

/* A snapshot and asynchronous requests. True means the request was accepted. */
void os_vpn_status(os_vpn_status_t *out);
bool os_vpn_connect(void); /* Legacy shorthand for Tailscale. */
bool os_vpn_start(os_vpn_mode_t mode);
os_vpn_mode_t os_vpn_mode(void);
bool os_vpn_disconnect(void);
bool os_vpn_forget(void);
