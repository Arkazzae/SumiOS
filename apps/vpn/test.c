#include <string.h>

#include "common/picture.h"
#include "gfx/stream.h"
#include "stage/stage.h"
#include "test.h"
#include "text.h"
#include "words.h"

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

static void modes(const char *language)
{
    char name[48];
    stage_language(language);
    stage_vpn(NULL);
    stage_open(&app_vpn);
    stage_press(OS_KEY_TAB, 0);
    snprintf(name, sizeof name, "wireguard-%s", language);
    CHECK(stage_picture(name));
    stage_type("f\n");
    CHECK_EQ(os_vpn_mode(), OS_VPN_WIREGUARD);
    CHECK_EQ(state(), OS_VPN_STARTING);
    stage_press(OS_KEY_RIGHT, 0);
    stage_wait(1200);
    CHECK_EQ(state(), OS_VPN_CONNECTED);
    stage_close();
    stage_open(&app_vpn);
    snprintf(name, sizeof name, "wireguard-up-%s", language);
    CHECK(stage_picture(name));
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(800);
    CHECK_EQ(state(), OS_VPN_OFF);
    for (int i = OS_VPN_NO_PROFILE; i <= OS_VPN_TIMEOUT; i++) {
        stage_vpn_mode(OS_VPN_WIREGUARD, &(os_vpn_status_t){.state = i});
        stage_wait(300);
        snprintf(name, sizeof name, "wireguard-%d-%s", i, language);
        CHECK(stage_picture(name));
    }
    stage_press(OS_KEY_RIGHT, 0);
    snprintf(name, sizeof name, "openvpn-%s", language);
    CHECK(stage_picture(name));
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(os_vpn_mode(), OS_VPN_OPENVPN);
    stage_wait(1200);
    CHECK_EQ(state(), OS_VPN_UNSUPPORTED);
    snprintf(name, sizeof name, "openvpn-check-%s", language);
    CHECK(stage_picture(name));
    stage_vpn_mode(OS_VPN_OPENVPN, &(os_vpn_status_t){.state = OS_VPN_INVALID_PROFILE});
    stage_wait(300);
    snprintf(name, sizeof name, "openvpn-invalid-%s", language);
    CHECK(stage_picture(name));
    stage_press(OS_KEY_LEFT, 0);
    stage_press(OS_KEY_ENTER, 0);
    CHECK_EQ(os_vpn_mode(), OS_VPN_WIREGUARD);
    stage_press(OS_KEY_ENTER, 0);
    stage_wait(800);
    stage_close();
}

static void compact_tabs(const char *language)
{
    static _Alignas(16) uint8_t packed[GFX_STRIDE_WHITE4(GFX_W) * GFX_ROWS];
    static _Alignas(16) uint16_t rgb[GFX_W * GFX_ROWS];
    _Alignas(16) uint16_t strip[8 * GFX_ROWS];
    gfx_surface_t s;
    stage_language(language);
    stage_vpn(NULL);
    void *app = calloc(1, app_vpn.memory);
    app_vpn.open(app, 0);
    gfx_surface_init(&s, packed, GFX_W, GFX_ROWS, GFX_WHITE4);
    gfx_app_layer_t layer = {.indexed = packed};
    for (int i = 0; i < 3; i++) {
        if (i)
            app_vpn.key(app, &(os_key_t){OS_KEY_TAB, 0, OS_PRESS}, 0);
        app_vpn.draw(app, &s, 0);
        for (int x = 0; x < GFX_W; x += 8) {
            gfx_stream(&(gfx_scene_t){.app = &layer}, x, 8, strip);
            for (int j = 0; j < 8; j++)
                for (int y = 0; y < GFX_H; y++)
                    rgb[y * GFX_W + x + j] = strip[j * GFX_ROWS + y];
        }
        char name[128];
        snprintf(name, sizeof name, APP_FOLDER "/pictures/compact-%d-%s.png", i, language);
        CHECK(picture_same(name, rgb, GFX_W, GFX_H));
    }
    app_vpn.close(app);
    free(app);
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

/* Each text whole in the place that draws it, for every language. */
static void widths(const char *language)
{
    static const struct {
        text_t first, last;
        os_font_t font;
        int room;
    } places[] = {
        {TEXT_SCAN, TEXT_PHONE, OS_FONT_15_BOLD, 93},
        {TEXT_SIGN_IN, TEXT_SIGN_IN, OS_FONT_14, 93},
        {TEXT_CANCEL, TEXT_CANCEL, OS_FONT_14_BOLD, 129},
        {TEXT_CHECK_WIFI, TEXT_CHECK_WIFI, OS_FONT_14, 220},
        {TEXT_FORGET_DEVICE, TEXT_FORGET_DEVICE, OS_FONT_19_BOLD, 220},
        {TEXT_ERASE_LOCAL, TEXT_ERASE_LOCAL, OS_FONT_14, 220},
        {TEXT_CLOSE_PORTAL, TEXT_CLOSE_PORTAL, OS_FONT_14, 220},
        {TEXT_STOP_AUDIO, TEXT_STOP_AUDIO, OS_FONT_14, 220},
        {TEXT_NO_VPN, TEXT_NO_VPN, OS_FONT_14, 220},
        {TEXT_NO_ENGINE, TEXT_NO_ENGINE, OS_FONT_14, 220},
        {TEXT_CHECK_ADDRESS, TEXT_CHECK_ADDRESS, OS_FONT_14, 220},
        {TEXT_CHECK_NETWORK, TEXT_CHECK_NETWORK, OS_FONT_14, 220},
        {TEXT_REJECTED, TEXT_REJECTED, OS_FONT_14, 220},
        {TEXT_ERASE, TEXT_CLOSE, OS_FONT_14_BOLD, 129},
        {TEXT_CHECK, TEXT_RETRY, OS_FONT_14_BOLD, 129},
        {TEXT_ESC_CANCEL, TEXT_MODE, OS_FONT_14, 87},
        {TEXT_CLOSE, TEXT_CLOSE, OS_FONT_14, 87},
        {TEXT_DISCONNECTED, TEXT_DISCONNECTED, OS_FONT_19_BOLD, 220},
        {TEXT_PROFILE_ONLY, TEXT_PROFILE_ONLY, OS_FONT_19_BOLD, 220},
        {TEXT_CONNECTING, TEXT_CHECKING, OS_FONT_19_BOLD, 220},
        {TEXT_DISCONNECTING, TEXT_DISCONNECTING, OS_FONT_19_BOLD, 220},
        {TEXT_NO_WIFI, TEXT_NO_WIFI, OS_FONT_19_BOLD, 220},
        {TEXT_PORTAL, TEXT_PORTAL, OS_FONT_19_BOLD, 220},
        {TEXT_LOW_MEMORY, TEXT_LOW_MEMORY, OS_FONT_19_BOLD, 220},
        {TEXT_UNAVAILABLE, TEXT_UNAVAILABLE, OS_FONT_19_BOLD, 220},
        {TEXT_MISSING_PROFILE, TEXT_MISSING_PROFILE, OS_FONT_19_BOLD, 220},
        {TEXT_INVALID_PROFILE, TEXT_INVALID_PROFILE, OS_FONT_19_BOLD, 220},
        {TEXT_NO_TUNNEL, TEXT_NO_TUNNEL, OS_FONT_19_BOLD, 220},
        {TEXT_UNSUPPORTED, TEXT_UNSUPPORTED, OS_FONT_19_BOLD, 220},
        {TEXT_DNS_ERROR, TEXT_DNS_ERROR, OS_FONT_19_BOLD, 220},
        {TEXT_TIMEOUT, TEXT_TIMEOUT, OS_FONT_19_BOLD, 220},
        {TEXT_LOGIN_FAILED, TEXT_LOGIN_FAILED, OS_FONT_19_BOLD, 220},
        {TEXT_VPN_ERROR, TEXT_VPN_ERROR, OS_FONT_19_BOLD, 220},
    };
    for (size_t i = 0; i < sizeof places / sizeof *places; i++)
        for (int id = (int)places[i].first; id <= (int)places[i].last; id++) {
            const char *t = text_in(language, (text_t)id);
            CHECK(gfx_text_width(os_font(places[i].font), t, strlen(t), 0) <= places[i].room);
        }
    /* Only the shorter "close" stands next to it. */
    const char *off = text_in(language, TEXT_DISCONNECT), *close = text_in(language, TEXT_CLOSE);
    CHECK(gfx_text_width(os_font(OS_FONT_14_BOLD), off, strlen(off), 0) + 6 +
              gfx_text_width(os_font(OS_FONT_14), close, strlen(close), 0) <=
          216);
    char line[64];
    text_peers(language, line, sizeof line, "999");
    CHECK(gfx_text_width(os_font(OS_FONT_14), line, strlen(line), 0) <= 220);
}

int main(void)
{
    compact_login();
    unsigned before = stage_changes();
    screens("en");
    screens("pl");
    modes("en");
    modes("pl");
    compact_tabs("en");
    compact_tabs("pl");
    for (int i = 0; i < LANGUAGES; i++) {
        stage_language(languages[i]);
        stage_vpn(NULL);
        stage_open(&app_vpn);
        stage_press(OS_KEY_ENTER, 0);
        stage_wait(1200);
        CHECK(pictured("login", languages[i]));
        stage_wait(12500);
        CHECK(pictured("connected", languages[i]));
        stage_close();
    }
    for (int i = 0; i < TEXT_LANGUAGES; i++)
        widths(text_codes[i]);
    CHECK_EQ(stage_changes(), before);
    TEST_END();
}
