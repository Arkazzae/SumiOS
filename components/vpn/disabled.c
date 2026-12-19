#include "vpn/vpn.h"

void vpn_status(vpn_status_t *out) { *out = (vpn_status_t){.state = VPN_UNAVAILABLE}; }
bool vpn_connect(void) { return false; }
bool vpn_disconnect(void) { return false; }
bool vpn_forget(void) { return false; }
bool vpn_busy(void) { return false; }
bool vpn_portal_hold(bool hold) { (void)hold; return true; }
bool vpn_start(vpn_mode_t mode) { (void)mode; return false; }
vpn_mode_t vpn_mode(void) { return VPN_TAILSCALE; }
