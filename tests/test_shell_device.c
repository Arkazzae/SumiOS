/* The rows of Settings and their pages in a build that takes its updates from the memory card: what
 * the device says of its parts, the motion sensor, the last error, the update and the portal. */
#include <string.h>

#include "../components/shell/src/internal.h"
#include "test.h"

static const char *const apps[] = {"Clock", "Files", "Music", "Snake"};

static void app(int i, const char *language, shell_app_t *out)
{
    (void)language;
    *out = (shell_app_t){apps[i], apps[i], gfx_icon_clock.data, 0, apps[i]};
}

/* The last error, of an app, of one that is gone or of the system. */
static bool failed;
static const char *culprit;

static bool last_error(char id[LIVE_ID], char report[SHELL_REPORT])
{
    if (!failed)
        return false;
    snprintf(id, LIVE_ID, "%s", culprit);
    snprintf(report, SHELL_REPORT, "0.1.0 cause 28\nPC 0x42001234\n\nup 00:00:12");
    return true;
}

static link_t link;
static live_play_t playing;
static shell_config_t config = {app, 4, false, false, false, false, "0.1.0", &link, &playing, NULL, NULL, last_error, NULL, NULL};
static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];

static void press(shell_t *sh, uint16_t code)
{
    shell_key(sh, (os_key_t){code, 0, OS_PRESS}, 0);
    shell_key(sh, (os_key_t){code, 0, OS_RELEASE}, 0);
}

static void draw(shell_t *sh)
{
    gfx_surface_t s;
    gfx_scene_t scene;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(sh, &s, &scene, 0);
    CHECK(scene.white == layer);
}

static int asked(shell_t *sh)
{
    link_request_t r;
    return shell_request(sh, &r) ? (int)r.ask : -1;
}

static int page(const shell_t *sh)
{
    return sh->pages[sh->depth - 1];
}

static int row(const shell_t *sh)
{
    return sh->rows[sh->depth - 1];
}

static int row_of(shell_t *sh, int what, int page)
{
    item_t it;
    for (int i = 0; item(sh, page, i, &it, 0); i++)
        if (it.what == what)
            return i;
    return -1;
}

static void walk_to(shell_t *sh, int what)
{
    int at = row_of(sh, what, page(sh));
    CHECK(at >= 0);
    while (row(sh) < at)
        press(sh, OS_KEY_DOWN);
    while (row(sh) > at)
        press(sh, OS_KEY_UP);
}

static const char *value_of(shell_t *sh, int what)
{
    static char text[64];
    item_t it;
    int at = row_of(sh, what, page(sh));
    CHECK(at >= 0);
    if (at < 0 || !item(sh, page(sh), at, &it, 0) || !it.row.value)
        return "";
    snprintf(text, sizeof text, "%s", it.row.value);
    return text;
}

/* Every row by keys alone, in a language. */
static void device_rows(const char *language)
{
    shell_t sh;
    shell_settings_t s = {
        "en", 7, 5, 1, 0, true, true, true, true, true, 0, false, SHELL_ICONS_CLASSIC};
    memcpy(s.language, language, 3);
    link = (link_t){.flash_free = 2112, .card_free = LINK_NO_CARD};
    link.wifi.connected = link.bluetooth.connected = -1;
    link.fixed_firmware = link.card_update = link.usb_portal = true;
    link.device = (link_device_t){240, true, true, LINK_MOTION_OFF, {0}};
    config.error = last_error;
    failed = false;
    shell_start(&sh, &config, &s);
    press(&sh, OS_KEY_RIGHT);
    press(&sh, OS_KEY_LEFT);
    press(&sh, OS_KEY_ENTER);
    CHECK(sh.screen == SHELL_SETTINGS && sh.depth == 1);

    /* The portal and a file from a script are views of the system's own: the row stays. */
    walk_to(&sh, ROW_PORTAL);
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(page(&sh), PAGE_PORTAL);
    CHECK_EQ(items(&sh, PAGE_PORTAL), 2);
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(asked(&sh), LINK_PORTAL_VIEW);
    press(&sh, OS_KEY_DOWN);
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(asked(&sh), LINK_SCRIPT);
    CHECK(page(&sh) == PAGE_PORTAL && row(&sh) == 1);
    press(&sh, OS_KEY_ESC);

    /* An update waits for Enter, as looking at the card stops the music. */
    walk_to(&sh, ROW_UPDATE);
    press(&sh, OS_KEY_ENTER);
    CHECK(shell_update_shown(&sh));
    CHECK_EQ(asked(&sh), -1);
    draw(&sh);
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(asked(&sh), LINK_UPDATE_LOOK);
    for (int why = LINK_UPDATE_NO_FILE; why <= LINK_UPDATE_INVALID; why++) {
        link.update = (link_update_t){.state = LINK_UPDATE_FAILED, .why = (uint8_t)why};
        shell_link(&sh);
        draw(&sh);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(asked(&sh), LINK_UPDATE_LOOK);
    }
    link.update = (link_update_t){.state = LINK_UPDATE_FOUND, .version = "1.4.3", .card = true};
    shell_link(&sh);
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(asked(&sh), LINK_UPDATE_INSTALL);
    link.update.state = LINK_UPDATE_INSTALLING;
    shell_link(&sh);
    press(&sh, OS_KEY_ESC);
    CHECK_EQ(asked(&sh), LINK_UPDATE_STOP);
    link.update = (link_update_t){0};
    shell_link(&sh);
    if (shell_update_shown(&sh))
        press(&sh, OS_KEY_ESC);
    CHECK_EQ(page(&sh), PAGE_MAIN);
    while (asked(&sh) >= 0)
        ;

    /* This device: what the parts say, and Erase stays the last. */
    walk_to(&sh, ROW_DEVICE);
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(items(&sh, PAGE_DEVICE), 10);
    CHECK_EQ(row_of(&sh, ROW_ERASE, PAGE_DEVICE), 9);
    CHECK_EQ(row_of(&sh, ROW_TEST_VERSIONS, PAGE_DEVICE), -1);
    CHECK(!strcmp(value_of(&sh, ROW_CHIP), "240 MHz"));
    CHECK(!strcmp(value_of(&sh, ROW_SCREEN), "240 × 135"));
    CHECK(!strcmp(value_of(&sh, ROW_KEYBOARD), text_in(language, TEXT_WORKS)));
    link.device.screen = link.device.keyboard = false;
    CHECK(!strcmp(value_of(&sh, ROW_SCREEN), text_in(language, TEXT_NO_ANSWER)));
    CHECK(!strcmp(value_of(&sh, ROW_KEYBOARD), text_in(language, TEXT_NO_ANSWER)));

    /* Without an error the row says so and does not open. */
    CHECK(!strcmp(value_of(&sh, ROW_ERROR), text_in(language, TEXT_NO_ERROR)));
    walk_to(&sh, ROW_ERROR);
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(page(&sh), PAGE_DEVICE);
    failed = true;
    static const char *const from[][2] = {{"", "SumiOS"}, {"gone-app", "gone-app"}};
    for (int i = 0; i < 2; i++) {
        culprit = from[i][0];
        CHECK(!strcmp(value_of(&sh, ROW_ERROR), from[i][1]));
    }
    culprit = apps[3];
    CHECK(!strcmp(value_of(&sh, ROW_ERROR), apps[3]));
    press(&sh, OS_KEY_ENTER);
    CHECK(shell_error_shown(&sh));
    draw(&sh);
    press(&sh, OS_KEY_ENTER);
    CHECK(shell_error_shown(&sh));
    press(&sh, OS_KEY_ESC);
    CHECK(page(&sh) == PAGE_DEVICE && row(&sh) == row_of(&sh, ROW_ERROR, PAGE_DEVICE));

    /* The motion sensor runs while its page shows. */
    walk_to(&sh, ROW_MOTION);
    CHECK(!shell_motion_shown(&sh));
    press(&sh, OS_KEY_ENTER);
    CHECK(shell_motion_shown(&sh));
    CHECK_EQ(items(&sh, PAGE_MOTION), 1);
    link.device.motion = LINK_MOTION_ON;
    link.device.tilt[2] = -1004;
    CHECK_EQ(items(&sh, PAGE_MOTION), 3);
    press(&sh, OS_KEY_DOWN);
    press(&sh, OS_KEY_DOWN);
    item_t z;
    CHECK(item(&sh, PAGE_MOTION, 2, &z, 0) && !strcmp(z.row.value, "-1004 mg"));
    /* It stops answering with the last axis chosen. */
    link.device.motion = LINK_MOTION_FAILED;
    shell_link(&sh);
    CHECK_EQ(row(&sh), 0);
    CHECK(item(&sh, PAGE_MOTION, 0, &z, 0) &&
          !strcmp(z.row.label, text_in(language, TEXT_NO_ANSWER)));
    draw(&sh);
    shell_go_home(&sh);
    CHECK(!shell_motion_shown(&sh));

    /* Without what the parts say, the page is as before. */
    link.device = (link_device_t){0};
    link.fixed_firmware = link.card_update = link.usb_portal = false;
    config.error = NULL;
    failed = false;
    press(&sh, OS_KEY_ENTER);
    shell_go_home(&sh);
    CHECK_EQ(items(&sh, PAGE_DEVICE), 6);
}

/* The row of the Portal's page at `i`, by what it does and its value. */
static bool is(const shell_t *sh, int i, int what, const char *value)
{
    item_t it;
    return item(sh, PAGE_PORTAL, i, &it, 0) && it.what == what &&
           (value ? it.row.value && !strcmp(it.row.value, value) : !it.row.value);
}

/* The Portal over Wi-Fi between the two views: a switch, then its address or why it is off. Only
 * one of the two Portals can be turned on. */
static void air(void)
{
    static const shell_settings_t set_up = {
        "en", 7, 5, 1, 0, true, true, true, true, true, 0, false, SHELL_ICONS_CLASSIC};
    static const struct {
        uint8_t why;
        const char *text;
    } ends[] = {
        {LINK_PORTAL_OPEN_NETWORK, "Network has no password"},
        {LINK_PORTAL_FORGOTTEN, "Off: unused for 10 minutes"},
        {LINK_PORTAL_WRONG_CODES, "Off: ten wrong codes"},
    };
    shell_t sh;
    link_request_t r;
    item_t it;
    link = (link_t){.card_free = LINK_NO_CARD, .wifi = {.on = true, .connected = -1}, .bluetooth = {.connected = -1}};
    config.wifi = config.portal = true;
    link.fixed_firmware = link.card_update = link.usb_portal = true;
    shell_start(&sh, &config, &set_up);
    press(&sh, OS_KEY_RIGHT);
    press(&sh, OS_KEY_LEFT);
    press(&sh, OS_KEY_ENTER);
    walk_to(&sh, ROW_PORTAL);
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(items(&sh, PAGE_PORTAL), 3);
    CHECK(is(&sh, 0, ROW_PORTAL_VIEW, NULL) && is(&sh, 2, ROW_SCRIPT, NULL));
    CHECK(item(&sh, PAGE_PORTAL, 1, &it, 0) && it.what == ROW_PORTAL_SWITCH);
    CHECK(!strcmp(it.row.label, "Wi-Fi Portal"));

    /* On: the page with the code opens, and the sign is in the bar. */
    press(&sh, OS_KEY_DOWN);
    press(&sh, OS_KEY_ENTER);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL && r.on);
    CHECK_EQ(sh.edit, EDIT_PORTAL);
    link.portal.state = LINK_PORTAL_STARTING;
    shell_link(&sh);
    draw(&sh);
    CHECK(!status(&sh, NULL).portal);
    link.portal = (link_portal_t){.state = LINK_PORTAL_ON, .address = 0xc0a80117, .code = "482913"};
    shell_link(&sh);
    draw(&sh);
    CHECK(status(&sh, NULL).portal);
    press(&sh, OS_KEY_ESC);
    CHECK_EQ(items(&sh, PAGE_PORTAL), 4);
    CHECK(is(&sh, 0, ROW_PORTAL_WHY, "Unavailable") && is(&sh, 2, ROW_PORTAL_SHOW, "192.168.1.23"));
    CHECK(is(&sh, 3, ROW_SCRIPT, NULL));
    press(&sh, OS_KEY_UP);
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(asked(&sh), -1);
    press(&sh, OS_KEY_DOWN);
    press(&sh, OS_KEY_ENTER);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL && !r.on);

    /* It ended: the reason stays under the switch, which turns it on again. */
    for (size_t i = 0; i < sizeof ends / sizeof *ends; i++) {
        link.portal = (link_portal_t){.state = LINK_PORTAL_FAILED, .why = ends[i].why};
        shell_link(&sh);
        draw(&sh);
        CHECK(!status(&sh, NULL).portal);
        CHECK(is(&sh, 0, ROW_PORTAL_VIEW, NULL));
        CHECK(item(&sh, PAGE_PORTAL, 2, &it, 0) && !strcmp(it.row.label, ends[i].text));
    }
    press(&sh, OS_KEY_ENTER);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL && r.on);
    press(&sh, OS_KEY_ESC);

    /* By cable: the switch waits, and the bar is as ever. */
    link.portal = (link_portal_t){.state = LINK_PORTAL_ON, .usb = true};
    shell_link(&sh);
    draw(&sh);
    CHECK(!status(&sh, NULL).portal);
    CHECK_EQ(items(&sh, PAGE_PORTAL), 3);
    CHECK(is(&sh, 0, ROW_PORTAL_VIEW, NULL) && is(&sh, 1, ROW_PORTAL_WHY, "Unavailable"));
    press(&sh, OS_KEY_ENTER);
    CHECK_EQ(asked(&sh), -1);
    config.wifi = config.portal = false;
    link = (link_t){0};
}

/* Each of the four stands alone: its rows, steps and tiles come with it and with nothing else. */
static void flags(void)
{
    static const shell_settings_t set_up = {
        "en", 7, 5, 1, 0, true, true, true, true, true, 0, false, SHELL_ICONS_CLASSIC};
    for (int i = 0; i < 32; i++) {
        bool wifi = i & 1, bluetooth = i & 2, store = i & 4, portal = i & 8, cable = i & 16;
        shell_t sh;
        link = (link_t){.flash_free = 2112, .card_free = LINK_NO_CARD};
        link.wifi.on = link.bluetooth.on = true;
        link.wifi.connected = link.bluetooth.connected = -1;
        config.wifi = wifi;
        config.bluetooth = bluetooth;
        config.store = store;
        config.portal = portal;
        link.fixed_firmware = link.card_update = link.usb_portal = cable;
        shell_start(&sh, &config, &set_up);
        press(&sh, OS_KEY_RIGHT);
        press(&sh, OS_KEY_LEFT);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(sh.screen, SHELL_SETTINGS); /* Still the last tile. */
        unsigned there = 0;
        item_t it;
        for (int k = 0; item(&sh, PAGE_MAIN, k, &it, 0); k++)
            there |= 1u << it.what;
        CHECK_EQ(there >> ROW_WIFI & 1, wifi);
        CHECK_EQ(there >> ROW_BLUETOOTH & 1, bluetooth);
        CHECK_EQ(there >> ROW_PORTAL & 1, portal || cable);
        CHECK(there >> ROW_UPDATE & 1 && there >> ROW_TIME & 1);
        press(&sh, OS_KEY_ESC);
        press(&sh, OS_KEY_LEFT);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(sh.screen == SHELL_STORE, store);
        CHECK_EQ(asked(&sh), store ? (int)LINK_STORE_LOOK : -1);

        /* The search finds each by its name, and Wi-Fi opens on its page. */
        static const struct {
            const char *word;
            int bit;
        } words[] = {{"bluetooth", 2}, {"store", 4}, {"wi-fi", 1}};
        for (int k = 0; k < 3; k++) {
            shell_start(&sh, &config, &set_up);
            for (const char *c = words[k].word; *c; c++)
                press(&sh, (uint16_t)*c);
            CHECK_EQ(sh.found_count > 0, (i & words[k].bit) != 0);
        }
        if (wifi) {
            press(&sh, OS_KEY_ENTER);
            CHECK_EQ(page(&sh), PAGE_WIFI);
            press(&sh, OS_KEY_ENTER);
            CHECK_EQ(asked(&sh), LINK_WIFI);
        }

        /* The network brings the time only over Wi-Fi. */
        shell_start(&sh, &config, &set_up);
        for (const char *c = "time"; *c; c++)
            press(&sh, (uint16_t)*c);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(page(&sh), PAGE_TIME);
        press(&sh, OS_KEY_DOWN);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(asked(&sh), wifi ? (int)LINK_SYNC : -1);
        CHECK_EQ(sh.edit, wifi ? EDIT_NONE : EDIT_CLOCK);

        /* So does the step of the first start. */
        shell_settings_t s = set_up;
        s.done = false;
        shell_start(&sh, &config, &s);
        press(&sh, OS_KEY_ENTER);
        CHECK_EQ(sh.step, wifi ? STEP_NETWORKS : STEP_CLOCK);
        CHECK_EQ(asked(&sh), wifi ? (int)LINK_SCAN : -1);
    }
    config.wifi = config.bluetooth = config.store = config.portal = false;
}

int main(void)
{
    flags();
    air();
    device_rows("en");
    device_rows("pl");
    TEST_END();
}
