/* A test package from the card that imports services no pinned app uses:
 * the VPN calls and the album cover. On a board without them it must
 * still open, and each call must refuse. */
#include "sumios/app.h"
#include "sumios/play.h"
#include "sumios/vpn.h"
#include "../probe.h"

static void open(void *app, int64_t now)
{
    (void)now;
    probe_t *p = app;
    os_vpn_status_t status = {.state = OS_VPN_CONNECTED};
    os_vpn_status(&status);
    p->state = status.state;
    p->mode = os_vpn_mode();
    p->accepted = os_vpn_connect() + os_vpn_start(OS_VPN_WIREGUARD) + os_vpn_disconnect() +
                  os_vpn_forget() + os_play_album(NULL, NULL);
    p->opened = PROBE_OPENED;
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)app, (void)k, (void)now;
    return false;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)s, (void)now;
    return OS_NEVER;
}

const os_app_t app_probe = {SUMIOS_API, sizeof(probe_t), open, close, key, draw};
