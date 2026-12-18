#include <string.h>

#include "stage/stage.h"
#include "test.h"

extern const os_app_t app_vpn;

static os_vpn_state_t state(void)
{
    os_vpn_status_t status;
    os_vpn_status(&status);
    return status.state;
}

static void screens(const char *language)
{
    char name[48];
    stage_language(language);
    stage_vpn(NULL);
    stage_open(&app_vpn);
    snprintf(name, sizeof name, "off-%s", language);
    CHECK(stage_picture(name));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(state(), OS_VPN_STARTING);
    stage_wait(1200);
    snprintf(name, sizeof name, "login-%s", language);
    CHECK(stage_picture(name));
    stage_wait(12500);
    CHECK_EQ(state(), OS_VPN_CONNECTED);
    snprintf(name, sizeof name, "connected-%s", language);
    CHECK(stage_picture(name));
    stage_press(OS_KEY_ESC, 0);
    CHECK(!stage_is_open());
    stage_open(&app_vpn);
    CHECK_EQ(state(), OS_VPN_CONNECTED);
    stage_hold(OS_KEY_ENTER, 1000);
    CHECK_EQ(state(), OS_VPN_OFF);
    stage_type("f");
    snprintf(name, sizeof name, "forget-%s", language);
    CHECK(stage_picture(name));
    stage_press(OS_KEY_ESC, 0);
    stage_type("\n");
    stage_wait(1200);
    CHECK_EQ(state(), OS_VPN_CONNECTED);
    stage_type("\n");
    stage_wait(800);
    stage_type("f\n");
    CHECK_EQ(state(), OS_VPN_STOPPING);
    stage_wait(800);
    stage_type("\n");
    stage_wait(1200);
    CHECK_EQ(state(), OS_VPN_LOGIN);
    stage_type("\n");
    CHECK_EQ(state(), OS_VPN_STOPPING);
    stage_wait(800);
    for (int i = OS_VPN_NO_WIFI; i <= OS_VPN_PORTAL; ++i) {
        stage_vpn(&(os_vpn_status_t){.state = i});
        stage_wait(300);
        snprintf(name, sizeof name, "error-%d-%s", i, language);
        CHECK(stage_picture(name));
        stage_type("\n");
        CHECK_EQ(state(), i == OS_VPN_PORTAL ? OS_VPN_PORTAL : OS_VPN_STARTING);
    }
    stage_vpn(&(os_vpn_status_t){.state = OS_VPN_LOGIN,
                                 .login_url = "https://login.tailscale.com.example.org/a/fake"});
    stage_wait(300);
    snprintf(name, sizeof name, "invalid-%s", language);
    CHECK(stage_picture(name));
    stage_vpn(&(os_vpn_status_t){.state = OS_VPN_UNAVAILABLE});
    stage_wait(300);
    snprintf(name, sizeof name, "unavailable-%s", language);
    CHECK(stage_picture(name));
    stage_close();
}

int main(void)
{
    unsigned before = stage_changes();
    screens("en");
    screens("pl");
    CHECK_EQ(stage_changes(), before);
    TEST_END();
}
