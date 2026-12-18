#include <string.h>

#include "gfx/stream.h"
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

static void compact_login(void)
{
    static _Alignas(16) uint8_t packed[GFX_STRIDE_WHITE4(GFX_W) * GFX_ROWS];
    static _Alignas(16) uint16_t rgb[GFX_W * GFX_ROWS];
    gfx_surface_t s;
    stage_vpn(&(os_vpn_status_t){.state = OS_VPN_LOGIN,
                                 .login_url = "https://login.tailscale.com/a/stage-example-only"});
    for (int i = 0; i < 2; i++) {
        void *app = calloc(1, app_vpn.memory);
        app_vpn.open(app, 0);
        gfx_surface_init(&s, i ? (void *)packed : (void *)rgb, GFX_W, GFX_ROWS,
                         i ? GFX_WHITE4 : GFX_RGB565);
        app_vpn.draw(app, &s, 0);
        app_vpn.close(app);
        free(app);
    }
    gfx_app_layer_t layer = {.indexed = packed};
    _Alignas(16) uint16_t strip[8 * GFX_ROWS];
    int dark = 0;
    for (int x = 104; x < GFX_W; x += 8) {
        gfx_stream(&(gfx_scene_t){.app = &layer}, x, 8, strip);
        for (int i = 0; i < 8; i++)
            for (int y = 0; y < GFX_H; y++) {
                uint16_t v = strip[i * GFX_ROWS + y];
                CHECK(v == 0 || v == 0xffff);
                CHECK_EQ(v, rgb[y * GFX_W + x + i]);
                dark += !v;
            }
    }
    CHECK(dark > 1000);
}

int main(void)
{
    compact_login();
    unsigned before = stage_changes();
    screens("en");
    screens("pl");
    CHECK_EQ(stage_changes(), before);
    TEST_END();
}
