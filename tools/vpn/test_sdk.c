/* The host never starts a VPN. Exercise the app boundary with a synthetic status. */
#include <assert.h>
#include <string.h>
#include "system/services.h"
#include "sumios/vpn.h"
#include "vpn/vpn.h"

static bool allowed, held;
static int calls;
bool app_is_vpn(void) { return allowed; }
void app_hold(void) { assert(!held); held = true; }
void app_release(void) { assert(held); held = false; }

static vpn_mode_t last;
bool vpn_start(vpn_mode_t mode) { assert(held); ++calls; last = mode; return true; }
vpn_mode_t vpn_mode(void) { assert(held); return last; }
bool vpn_connect(void) { assert(held); ++calls; return true; }
bool vpn_disconnect(void) { assert(held); ++calls; return true; }
bool vpn_forget(void) { assert(held); ++calls; return true; }
void vpn_status(vpn_status_t *out)
{
    assert(held);
    ++calls;
    *out = (vpn_status_t){.state = VPN_LOGIN, .login_url = "test", .peers = 2};
}

int main(void)
{
    os_vpn_status_t status = {.state = OS_VPN_LOGIN, .login_url = "previous"};
    os_vpn_status(&status);
    assert(status.state == OS_VPN_UNAVAILABLE && !status.login_url[0]);
    assert(!os_vpn_connect() && !os_vpn_disconnect() && !os_vpn_forget() && !calls);
    assert(!os_vpn_start(OS_VPN_WIREGUARD) && os_vpn_mode() == OS_VPN_TAILSCALE);
    allowed = true;
    assert(!os_vpn_start((os_vpn_mode_t)-1) && !os_vpn_start((os_vpn_mode_t)3));
    os_vpn_status(NULL);
    os_vpn_status(&status);
    assert(status.state == OS_VPN_LOGIN && status.peers == 2 && !strcmp(status.login_url, "test"));
    assert(os_vpn_connect() && os_vpn_disconnect() && os_vpn_forget());
    assert(calls == 4 && !held);
    assert(os_vpn_start(OS_VPN_WIREGUARD) && os_vpn_mode() == OS_VPN_WIREGUARD);
    assert(os_vpn_start(OS_VPN_OPENVPN) && os_vpn_mode() == OS_VPN_OPENVPN);
    assert(calls == 6 && !held);
    return 0;
}
