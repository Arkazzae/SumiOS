#include "wg.h"

bool wg_route_ok(uint32_t local, uint32_t network, uint32_t mask, uint32_t endpoint,
                 uint32_t lan_ip, uint32_t lan_mask)
{
    /* Neither the tunnel nor its local IP can shadow Wi-Fi or the outer UDP peer. */
    return ((network ^ lan_ip) & mask & lan_mask) != 0 &&
           ((local ^ lan_ip) & lan_mask) != 0 &&
           (endpoint & mask) != network && endpoint != local;
}

vpn_state_t wg_progress(wg_progress_t *progress, int64_t us, bool session, bool link)
{
    if (!progress->deadline || progress->connected)
        progress->deadline = us + 30000000;
    progress->connected = session && link;
    if (progress->connected)
        return VPN_CONNECTED;
    return us >= progress->deadline ? VPN_TIMEOUT : VPN_STARTING;
}
