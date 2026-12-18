/* Offline simulation only. The login path is deliberately fictitious. */
#include "stage/stage.h"

static os_vpn_status_t current = {.state = OS_VPN_OFF};
static int64_t due;
static bool registered;

void stage_vpn(const os_vpn_status_t *status)
{
    current = status ? *status : (os_vpn_status_t){.state = OS_VPN_OFF};
    registered = current.state == OS_VPN_CONNECTED;
    due = 0;
}

void os_vpn_status(os_vpn_status_t *out)
{
    if (due && stage_now() >= due) {
        due = 0;
        if (current.state == OS_VPN_STOPPING)
            current = (os_vpn_status_t){.state = OS_VPN_OFF};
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
    return current.state != OS_VPN_UNAVAILABLE && current.state != OS_VPN_PORTAL &&
           current.state != OS_VPN_STOPPING;
}

bool os_vpn_connect(void)
{
    if (!available() || current.state == OS_VPN_STARTING || current.state == OS_VPN_LOGIN ||
        current.state == OS_VPN_CONNECTED)
        return false;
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
    registered = false;
    return true;
}
