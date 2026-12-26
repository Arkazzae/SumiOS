/* Exports of sdk/exports.h that a native image may be built without: the
 * VPN without the service layer, and the album picture. An app from the
 * card may import them, so each has a slot that refuses the way the
 * release does when the service is off. The real service of the same
 * name replaces these where it is linked. */
#include "sumios/devices.h"
#include "sumios/play.h"
#include "sumios/vpn.h"

#define ABSENT __attribute__((weak))

ABSENT void os_vpn_status(os_vpn_status_t *out)
{
    if (out)
        *out = (os_vpn_status_t){.state = OS_VPN_UNAVAILABLE};
}

ABSENT bool os_vpn_connect(void)
{
    return false;
}

ABSENT bool os_vpn_start(os_vpn_mode_t mode)
{
    (void)mode;
    return false;
}

ABSENT os_vpn_mode_t os_vpn_mode(void)
{
    return OS_VPN_TAILSCALE;
}

ABSENT bool os_vpn_disconnect(void)
{
    return false;
}

ABSENT bool os_vpn_forget(void)
{
    return false;
}

ABSENT bool os_play_album(const os_playing_t *expected, uint16_t *out)
{
    (void)expected;
    (void)out;
    return false;
}

ABSENT bool os_steps(int action, os_steps_t *out)
{
    (void)action;
    (void)out;
    return false;
}
