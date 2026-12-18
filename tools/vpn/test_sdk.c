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
    allowed = true;
    os_vpn_status(NULL);
    os_vpn_status(&status);
    assert(status.state == OS_VPN_LOGIN && status.peers == 2 && !strcmp(status.login_url, "test"));
    assert(os_vpn_connect() && os_vpn_disconnect() && os_vpn_forget());
    assert(calls == 4 && !held);
    return 0;
}
