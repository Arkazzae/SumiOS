/* Offline simulation only. The login path is deliberately fictitious. */
#include "stage/internal.h"
#include "stage/stage.h"

static os_vpn_status_t current = {.state = OS_VPN_OFF};
static os_vpn_mode_t mode;
static int64_t due;
static bool registered;

void stage_vpn(const os_vpn_status_t *status)
{
    stage_vpn_mode(OS_VPN_TAILSCALE, status);
}

void stage_vpn_mode(os_vpn_mode_t selected, const os_vpn_status_t *status)
{
    mode = selected;
    current = status ? *status : (os_vpn_status_t){.state = OS_VPN_OFF};
    registered = mode == OS_VPN_TAILSCALE && current.state == OS_VPN_CONNECTED;
    due = 0;
}

void os_vpn_status(os_vpn_status_t *out)
{
    if (!stage_is("vpn")) {
        if (out)
            *out = (os_vpn_status_t){.state = OS_VPN_UNAVAILABLE};
        return;
    }
    if (due && stage_now() >= due) {
        due = 0;
        if (current.state == OS_VPN_STOPPING)
            current = (os_vpn_status_t){.state = OS_VPN_OFF};
        else if (mode == OS_VPN_OPENVPN)
            current = (os_vpn_status_t){.state = OS_VPN_UNSUPPORTED};
        else if (mode == OS_VPN_WIREGUARD)
            current = (os_vpn_status_t){.state = OS_VPN_CONNECTED, .ip = "192.0.2.10", .peers = 1};
        else if (current.state == OS_VPN_STARTING && !registered) {
            current = (os_vpn_status_t){.state = OS_VPN_LOGIN,
                .login_url = "https://login.tailscale.com/a/stage-example-only"};
            due = stage_now() + 12000000;
        } else {
            registered = true;
            current = (os_vpn_status_t){.state = OS_VPN_CONNECTED, .ip = "100.101.102.103",
                                        .peers = 3};
        }
    }
    if (out)
        *out = current;
}

static bool available(void)
{
    return stage_is("vpn") && current.state != OS_VPN_UNAVAILABLE && current.state != OS_VPN_PORTAL &&
           current.state != OS_VPN_STOPPING;
}

bool os_vpn_connect(void)
{
    return os_vpn_start(OS_VPN_TAILSCALE);
}

os_vpn_mode_t os_vpn_mode(void)
{
    return stage_is("vpn") ? mode : OS_VPN_TAILSCALE;
}

bool os_vpn_start(os_vpn_mode_t selected)
{
    if ((unsigned)selected > OS_VPN_OPENVPN || !available() || current.state == OS_VPN_STARTING ||
        current.state == OS_VPN_LOGIN || current.state == OS_VPN_CONNECTED)
        return false;
    mode = selected;
    current = (os_vpn_status_t){.state = OS_VPN_STARTING};
    due = stage_now() + 800000;
    return true;
}

bool os_vpn_disconnect(void)
{
    if (!available())
        return false;
    current = (os_vpn_status_t){.state = OS_VPN_STOPPING};
    due = stage_now() + 400000;
    return true;
}

bool os_vpn_forget(void)
{
    if (!os_vpn_disconnect())
        return false;
    mode = OS_VPN_TAILSCALE;
    registered = false;
    return true;
}
