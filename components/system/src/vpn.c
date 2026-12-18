#include "sumios/vpn.h"
#include "system/services.h"
#include "vpn/vpn.h"
#include <string.h>

void os_vpn_status(os_vpn_status_t *out)
{
    if (!out)
        return;
    if (!app_is_vpn()) {
        *out = (os_vpn_status_t){.state = OS_VPN_UNAVAILABLE};
        return;
    }
    vpn_status_t status;
    app_hold();
    vpn_status(&status);
    app_release();
    _Static_assert(sizeof(status) == sizeof(*out), "VPN status ABI");
    memcpy(out, &status, sizeof(status));
}

static bool request(bool (*operation)(void))
{
    if (!app_is_vpn())
        return false;
    app_hold();
    bool accepted = operation();
    app_release();
    return accepted;
}

bool os_vpn_connect(void) { return request(vpn_connect); }
bool os_vpn_disconnect(void) { return request(vpn_disconnect); }
bool os_vpn_forget(void) { return request(vpn_forget); }

bool os_vpn_start(os_vpn_mode_t mode)
{
    if (!app_is_vpn() || (unsigned)mode > OS_VPN_OPENVPN)
        return false;
    app_hold();
    bool accepted = vpn_start((vpn_mode_t)mode);
    app_release();
    return accepted;
}

os_vpn_mode_t os_vpn_mode(void)
{
    if (!app_is_vpn())
        return OS_VPN_TAILSCALE;
    app_hold();
    os_vpn_mode_t mode = (os_vpn_mode_t)vpn_mode();
    app_release();
    return mode;
}
