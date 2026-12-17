/* Moments of the system screens as the shell draws them, against the approved pictures. */
#include "screen.h"
#include "shell/shell.h"

#define MS 1000LL

static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];

/* Draws the shell for `at` over whatever it drew before, as the device does. */
static void show(const char *name, shell_t *sh, int64_t at)
{
    gfx_surface_t s;
    gfx_scene_t scene;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(sh, &s, &scene, at);
    approve(name, &scene);
}

static const ui_app_t apps[] = {
    {"Clock", &gfx_icon_clock},     {"Weather", &gfx_icon_weather},   {"Files", &gfx_icon_files},
    {"Music", &gfx_icon_music},     {"Notes", &gfx_icon_notes},       {"Snake", &gfx_icon_snake},
    {"Żółty kot", &gfx_icon_store}, {"Settings", &gfx_icon_settings},
};
static const shell_config_t config = {apps, 8, 7, "0.1.0"};

static void press(shell_t *sh, uint16_t code, os_key_kind_t kind, int64_t now)
{
    shell_key(sh, (os_key_t){code, 0, kind}, now);
}

static void type(shell_t *sh, const char *text)
{
    while (*text)
        press(sh, (uint16_t)*text++, OS_PRESS, 0);
}

static void start(shell_t *sh)
{
    shell_start(sh, &config, 7);
    shell_status(sh, 64, 0);
}

int main(void)
{
    shell_t sh;
    start(&sh);
    show("shell-home-unset", &sh, 7 * 60 * 1000 * MS);

    /* The launcher a moment after a step, and while a held key repeats. */
    shell_time(&sh, 14 * 3600 + 5 * 60, 0);
    press(&sh, OS_KEY_ENTER, OS_PRESS, 0);
    show("shell-launcher", &sh, 0);
    press(&sh, OS_KEY_RIGHT, OS_PRESS, 0);
    show("shell-launcher-step", &sh, 90 * MS);
    press(&sh, OS_KEY_RIGHT, OS_REPEAT, 350 * MS);
    press(&sh, OS_KEY_RIGHT, OS_REPEAT, 440 * MS);
    press(&sh, OS_KEY_RIGHT, OS_REPEAT, 530 * MS);
    show("shell-launcher-held", &sh, 560 * MS);

    press(&sh, OS_KEY_ENTER, OS_PRESS, 2000 * MS);
    static const ui_dialog_t missing = {
        "Notes is not here yet", "It comes with a later version of CardOS.", {"OK", NULL}, 0};
    CHECK_EQ(shell_open(&sh), 4);
    shell_refuse(&sh, &missing);
    show("shell-refused", &sh, 2000 * MS);
    press(&sh, OS_KEY_ESC, OS_PRESS, 2000 * MS);

    type(&sh, "zol");
    show("shell-search", &sh, 2000 * MS);
    press(&sh, OS_KEY_ESC, OS_PRESS, 2000 * MS);
    type(&sh, "mussic");
    show("shell-search-typo", &sh, 2000 * MS);

    shell_go_home(&sh);
    type(&sh, "brigtness");
    press(&sh, OS_KEY_ENTER, OS_PRESS, 2000 * MS);
    show("shell-settings", &sh, 2000 * MS);
    press(&sh, OS_KEY_DOWN, OS_PRESS, 2000 * MS);
    press(&sh, OS_KEY_ENTER, OS_PRESS, 2000 * MS);
    press(&sh, OS_KEY_RIGHT, OS_PRESS, 2000 * MS);
    press(&sh, OS_KEY_UP, OS_PRESS, 2000 * MS);
    show("shell-settings-time", &sh, 2000 * MS);

    /* A low battery wins over the time that is not set. */
    start(&sh);
    shell_status(&sh, 9, 0);
    show("shell-home-low", &sh, 0);

    /* In Polish, where a setting is found by its English name as well. */
    start(&sh);
    shell_language(&sh, "pl");
    static const char *const brightness[] = {"jas", "bri", "brightness", "jasnosc"};
    for (int i = 0; i < 4; i++) {
        type(&sh, brightness[i]);
        CHECK_EQ(sh.found_count, 1);
        CHECK_EQ(sh.found[0], SHELL_APPS_MAX);
        CHECK(!sh.suggestion);
        press(&sh, OS_KEY_ESC, OS_PRESS, 0);
    }
    type(&sh, "brigtness");
    CHECK_EQ(sh.found_count, 1);
    CHECK_EQ(sh.found[0], SHELL_APPS_MAX);
    show("shell-search-pl", &sh, 0);
    press(&sh, OS_KEY_ENTER, OS_PRESS, 0);
    show("shell-settings-pl", &sh, 0);
    TEST_END();
}
