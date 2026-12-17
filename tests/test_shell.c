/* The system screens driven by scripts of keys with times, and facts of the radios that change
 * under them. */
#include <math.h>
#include <string.h>

#include "shell/cities.h"
#include "shell/shell.h"
#include "test.h"

#define MS     1000LL
#define MINUTE (60 * 1000 * MS)
/* 17 December 2026, 13:05 UTC, which is 14:05 in Warsaw. */
#define NOON_UTC ((int64_t)(city_days(2026, 12, 17) * 1440 + 13 * 60 + 5) * MINUTE)

enum { ROW_BRIGHTNESS = 2, ROW_TIME = 5, ROW_DEVICE = 7 }; /* Rows of the main page, with radios. */

/* By name: Calculator, Clock, Files, Music, Notes, Recorder, Remote, Snake, Terminal, Weather,
 * Żółty kot, then the shell's Settings. */
static const char *const apps[11] = {"Clock",    "Weather", "Files",      "Music",
                                     "Notes",    "Snake",   "Calculator", "Terminal",
                                     "Recorder", "Remote",  "Żółty kot"};

static void app(int i, const char *language, shell_app_t *out)
{
    (void)language;
    *out = (shell_app_t){apps[i], apps[i], gfx_icon_clock.data, 0};
}

static link_t link;
static shell_config_t config = {app, 11, "0.1.0", &link, true};
static const shell_settings_t set_up = {"en", 7, 5, 1, 0, true, true, true, true, true};
static const ui_dialog_t missing = {"Not here yet", "Later.", {"Close", "OK"}, 1};

static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];

static void key(shell_t *sh, uint16_t code, os_key_kind_t kind, int64_t now)
{
    shell_key(sh, (os_key_t){code, 0, kind}, now);
}

static void press(shell_t *sh, uint16_t code, int64_t now)
{
    key(sh, code, OS_PRESS, now);
    key(sh, code, OS_RELEASE, now);
}

static void type(shell_t *sh, const char *text, int64_t now)
{
    while (*text)
        press(sh, (uint16_t)*text++, now);
}

static gfx_surface_t draw_into(shell_t *sh, uint8_t *pixels, int64_t at)
{
    gfx_surface_t s;
    gfx_scene_t scene;
    gfx_surface_init(&s, pixels, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(sh, &s, &scene, at);
    CHECK(scene.white == pixels);
    return s;
}

static void draw(shell_t *sh, int64_t at)
{
    draw_into(sh, layer, at);
}

static float position(const shell_t *sh, int64_t t)
{
    return ui_spring_at(&sh->launcher, t);
}

static link_name_t name(const char *s)
{
    link_name_t n = {(uint8_t)strlen(s), {0}};
    memcpy(n.bytes, s, n.len);
    return n;
}

static bool named(const link_name_t *n, const char *s)
{
    return n->len == strlen(s) && !memcmp(n->bytes, s, n->len);
}

/* Networks in reach, strongest first. A name with '*' in front needs a password. */
static void near(const char *const *names, int count)
{
    link.wifi.near_count = (uint8_t)count;
    for (int i = 0; i < count; i++) {
        bool locked = names[i][0] == '*';
        link.wifi.near[i] = (link_network_t){name(names[i] + locked), (uint8_t)(3 - i % 3), locked};
    }
}

static void radios(bool on)
{
    link = (link_t){.flash_free = 2112, .card_free = LINK_NO_CARD};
    link.wifi.on = link.bluetooth.on = on;
    link.wifi.connected = link.bluetooth.connected = -1;
    config.radios = on;
}

static void start_with(shell_t *sh, const shell_settings_t *settings)
{
    shell_start(sh, &config, settings);
    draw(sh, 0);
}

static void start(shell_t *sh)
{
    radios(true);
    start_with(sh, &set_up);
}

/* The next request, or -1. */
static int asked(shell_t *sh, link_request_t *r)
{
    link_request_t ignored;
    return shell_request(sh, r ? r : &ignored) ? (int)(r ? r : &ignored)->ask : -1;
}

static void drain(shell_t *sh)
{
    while (asked(sh, NULL) >= 0)
        ;
}

static const char *found(const shell_t *sh, int i)
{
    int item = sh->found[i];
    return item < SHELL_APPS_MAX ? apps[item] : NULL;
}

static int page(const shell_t *sh)
{
    return sh->pages[sh->depth - 1];
}

static int row(const shell_t *sh)
{
    return sh->rows[sh->depth - 1];
}

static bool wiped(const shell_t *sh)
{
    for (size_t i = 0; i < sizeof sh->field; i++)
        if (sh->field[i])
            return false;
    return !sh->field_len;
}

static void launcher_wraps(void)
{
    shell_t sh;
    start(&sh);
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    press(&sh, OS_KEY_LEFT, 1000 * MS);
    CHECK_EQ(sh.launcher.target, 11);
    /* The row moves on from where it was, a whole turn later. */
    CHECK(fabsf(position(&sh, 1000 * MS) - 12) < 1e-4f);
    CHECK(position(&sh, 1100 * MS) < 12 && position(&sh, 1100 * MS) > 11);
    CHECK_EQ(position(&sh, 3000 * MS), 11);
    press(&sh, OS_KEY_RIGHT, 3000 * MS);
    press(&sh, OS_KEY_RIGHT, 3000 * MS);
    CHECK_EQ(sh.launcher.target, 1);
    CHECK(fabsf(position(&sh, 3000 * MS) + 1) < 1e-4f);

    /* Held: every repeat moves on, and the target never leaves the row. */
    for (int i = 0; i < 25; i++) {
        key(&sh, OS_KEY_LEFT, i ? OS_REPEAT : OS_PRESS, 4000 * MS + i * 90 * MS);
        CHECK(sh.launcher.target >= 0 && sh.launcher.target < 12);
    }
    CHECK_EQ(sh.launcher.target, 0);
    CHECK(!ui_spring_settled(&sh.launcher, 6200 * MS));
    CHECK_EQ(position(&sh, 9000 * MS), 0);

    /* Other repeats do nothing. */
    key(&sh, OS_KEY_ENTER, OS_REPEAT, 9000 * MS);
    key(&sh, OS_KEY_ESC, OS_REPEAT, 9000 * MS);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    CHECK_EQ(shell_open(&sh), -1);
}

static void redirects(void)
{
    shell_t sh;
    start(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    float before = position(&sh, 120 * MS), step = position(&sh, 120 * MS + 10) - before;
    CHECK(before > 0.5f && before < 2);
    press(&sh, OS_KEY_LEFT, 120 * MS);
    CHECK_EQ(sh.launcher.target, 1);
    /* No jump and no corner: it goes on from the same place at the same speed. */
    CHECK(fabsf(position(&sh, 120 * MS) - before) < 1e-4f);
    CHECK(fabsf(position(&sh, 120 * MS + 10) - position(&sh, 120 * MS) - step) < 1e-5f);
    CHECK_EQ(position(&sh, 2000 * MS), 1);
}

static void opens(void)
{
    shell_t sh;
    start(&sh);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(shell_open(&sh), 0); /* Clock, second by name. */
    CHECK_EQ(shell_open(&sh), -1);
    shell_refuse(&sh, &missing);
    CHECK(sh.dialog_open);
    press(&sh, OS_KEY_LEFT, 0);
    CHECK_EQ(sh.dialog.selected, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK_EQ(sh.dialog.selected, 1);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.dialog_open);
    CHECK_EQ(shell_answer(&sh), 1);
    CHECK_EQ(shell_answer(&sh), -1);
    shell_refuse(&sh, &missing);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(shell_answer(&sh), -1);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);

    /* Settings is not an app to open. */
    for (int i = 0; i < 10; i++)
        press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(shell_open(&sh), -1);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    CHECK_EQ(page(&sh), 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    CHECK_EQ(sh.launcher.target, 11);
}

static void searches(void)
{
    shell_t sh;
    start(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    type(&sh, "n", 0);
    CHECK_EQ(sh.screen, SHELL_SEARCH);
    /* At the start of a word first, then inside words: apps in the order of the row, then the
     * rows of settings. */
    CHECK_EQ(sh.found_count, 7);
    CHECK(!strcmp(found(&sh, 0), "Notes"));
    CHECK(!strcmp(found(&sh, 1), "Snake"));
    CHECK(!strcmp(found(&sh, 2), "Terminal"));
    CHECK_EQ(sh.found[3], SHELL_TILE_SETTINGS);
    CHECK_EQ(sh.found[4], SHELL_ROWS + ROW_BRIGHTNESS);
    type(&sh, "o", 0);
    CHECK_EQ(sh.found_count, 1);
    CHECK(!sh.suggestion);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK_EQ(sh.found_selected, 0);
    press(&sh, OS_KEY_BACKSPACE, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK_EQ(sh.found_selected, 2);
    press(&sh, OS_KEY_UP, 0);
    CHECK_EQ(sh.found_selected, 1);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(shell_open(&sh), 5);
    CHECK_EQ(sh.launcher.target, 7);

    /* Deleting the last character goes back. */
    press(&sh, OS_KEY_BACKSPACE, 0);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);

    /* From home, typing searches too, and Esc goes back there. */
    press(&sh, OS_KEY_ESC, 0);
    type(&sh, "ZOLTY", 0);
    CHECK_EQ(sh.found_count, 1);
    CHECK_EQ(sh.found[0], 10);
    type(&sh, " k", 0);
    CHECK_EQ(sh.found_count, 1);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.screen, SHELL_HOME);

    /* Typed Polish letters, and Backspace takes a whole one. */
    press(&sh, 0x17b, 0); /* Ż */
    press(&sh, 0xf3, 0);  /* ó */
    CHECK_EQ(sh.typed_len, 4);
    CHECK_EQ(sh.found_count, 1);
    CHECK_EQ(sh.found[0], 10);
    press(&sh, OS_KEY_BACKSPACE, 0);
    CHECK_EQ(sh.typed_len, 2);
    CHECK(!strcmp(sh.typed, "\xc5\xbb"));
    press(&sh, OS_KEY_BACKSPACE, 0);
    CHECK_EQ(sh.screen, SHELL_HOME);
    /* Alt and a letter without an accent type nothing. */
    shell_key(&sh, (os_key_t){'q', OS_ALT, OS_PRESS}, 0);
    CHECK_EQ(sh.screen, SHELL_HOME);

    /* A space or a key with Ctrl does not start a search. */
    press(&sh, ' ', 0);
    shell_key(&sh, (os_key_t){'a', OS_CTRL, OS_PRESS}, 0);
    CHECK_EQ(sh.screen, SHELL_HOME);

    /* Rows of settings are found as well and open on their row, or as their page. */
    type(&sh, "bright", 0);
    CHECK_EQ(sh.found[0], SHELL_ROWS + ROW_BRIGHTNESS);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    CHECK_EQ(sh.depth, 1);
    CHECK_EQ(row(&sh), ROW_BRIGHTNESS);
    CHECK_EQ(sh.launcher.target, 11);
    shell_go_home(&sh);
    type(&sh, "this dev", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.depth, 2);
    CHECK_EQ(sh.rows[0], ROW_DEVICE);
    /* Esc goes back to the main page, on that row. */
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.depth, 1);
    CHECK_EQ(row(&sh), ROW_DEVICE);

    /* Without radios their rows are not there to be found. */
    radios(false);
    start_with(&sh, &set_up);
    type(&sh, "wi", 0);
    for (int i = 0; i < sh.found_count; i++)
        CHECK(sh.found[i] < SHELL_ROWS);
    shell_go_home(&sh);
    type(&sh, "bright", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(row(&sh), 0);
    radios(true);

    /* A held Backspace leaves as well once the field is empty. */
    start(&sh);
    type(&sh, "mu", 0);
    key(&sh, OS_KEY_BACKSPACE, OS_PRESS, 0);
    key(&sh, OS_KEY_BACKSPACE, OS_REPEAT, 0);
    CHECK_EQ(sh.screen, SHELL_HOME);
    key(&sh, OS_KEY_BACKSPACE, OS_REPEAT, 0);
    CHECK_EQ(sh.screen, SHELL_HOME);

    /* Long text stops at the end of the field. */
    type(&sh, "x", 0);
    for (int i = 0; i < 40; i++)
        type(&sh, "x", 0);
    CHECK_EQ(sh.typed_len, SHELL_TYPED_MAX);
    CHECK_EQ(sh.found_count, 0);
}

static void typos(void)
{
    static const struct {
        const char *typed;
        int item; /* -1 for no guess */
    } cases[] = {
        {"mussic", 3},
        {"ntoes", 4},
        {"setings", SHELL_TILE_SETTINGS},
        {"brigthness", SHELL_ROWS + 2},
        {"zlty", 10},
        {"qqq", -1},
        {"calcualtor", 6},
        {"xy", -1},
        {"tmie", SHELL_ROWS + 5},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        shell_t sh;
        start(&sh);
        type(&sh, cases[i].typed, 0);
        if (cases[i].item < 0) {
            CHECK_EQ(sh.found_count, 0);
            continue;
        }
        CHECK_EQ(sh.found_count, 1);
        CHECK(sh.suggestion);
        CHECK_EQ(sh.found[0], cases[i].item);
    }
}

/* In Polish, where a setting is found by its English name as well. */
static void polish(void)
{
    shell_t sh;
    shell_settings_t pl = set_up;
    memcpy(pl.language, "pl", 3);
    radios(true);
    start_with(&sh, &pl);
    static const char *const brightness[] = {"jas", "bri", "brightness", "jasnosc"};
    for (int i = 0; i < 4; i++) {
        type(&sh, brightness[i], 0);
        CHECK_EQ(sh.found_count, 1);
        CHECK_EQ(sh.found[0], SHELL_ROWS + ROW_BRIGHTNESS);
        CHECK(!sh.suggestion);
        press(&sh, OS_KEY_ESC, 0);
    }
    type(&sh, "ustaw", 0);
    CHECK_EQ(sh.found[0], SHELL_TILE_SETTINGS);
}

static void steps(void)
{
    shell_t sh;
    start(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    CHECK_EQ(shell_backlight(&sh), 179);
    for (int i = 0; i < ROW_BRIGHTNESS; i++)
        press(&sh, OS_KEY_DOWN, 0);
    for (int i = 0; i < 5; i++)
        key(&sh, OS_KEY_RIGHT, i ? OS_REPEAT : OS_PRESS, 0);
    CHECK_EQ(sh.settings.brightness, 10);
    CHECK_EQ(shell_backlight(&sh), 255);
    CHECK(shell_changed(&sh));
    CHECK(!shell_changed(&sh));
    for (int i = 0; i < 12; i++)
        press(&sh, OS_KEY_LEFT, 0);
    CHECK_EQ(sh.settings.brightness, 1);
    CHECK_EQ(shell_backlight(&sh), 26);
    CHECK(shell_changed(&sh));

    press(&sh, OS_KEY_DOWN, 0);
    for (int i = 0; i < 12; i++)
        press(&sh, OS_KEY_LEFT, 0);
    CHECK_EQ(sh.settings.volume, 0);
    for (int i = 0; i < 3; i++)
        press(&sh, OS_KEY_RIGHT, 0);
    CHECK_EQ(sh.settings.volume, 3);

    /* The screen goes off after 30 s, 1, 2 or 5 min, or never. */
    press(&sh, OS_KEY_DOWN, 0);
    static const int64_t off[] = {30 * 1000 * MS, MINUTE, 2 * MINUTE, 5 * MINUTE, INT64_MAX};
    for (int i = 0; i < 6; i++)
        press(&sh, OS_KEY_LEFT, 0);
    for (int i = 0; i < 5; i++) {
        CHECK_EQ(sh.settings.screen_off, i);
        CHECK_EQ(shell_screen_off(&sh), off[i]);
        press(&sh, OS_KEY_RIGHT, 0);
    }
    CHECK_EQ(sh.settings.screen_off, 4);
    shell_changed(&sh);

    /* Rows that are pages take Left and Right without a change. */
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK(!shell_changed(&sh));
    CHECK_EQ(sh.depth, 1);
}

/* The time page, and the clock set by hand in the zone of the device. */
static void clock_by_hand(void)
{
    shell_t sh;
    radios(false);
    shell_settings_t s = set_up;
    s.clock_24 = false;
    start_with(&sh, &s);
    type(&sh, "time", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(page(&sh), 3);
    /* Without radios: date and time, the zone and the 24-hour clock, even though the stored
     * setting says the network sets the clock. */
    int64_t t = 75 * MINUTE + 30 * 1000 * MS;
    press(&sh, OS_KEY_ENTER, t);
    CHECK(sh.edit);
    /* An unknown clock starts at noon on 1 January 2026. */
    CHECK_EQ(sh.clock[0], 12);
    CHECK_EQ(sh.clock[2], 1);
    CHECK_EQ(sh.clock[3], 1);
    CHECK_EQ(sh.clock[4], 2026);
    CHECK(!shell_typing(&sh));
    type(&sh, "1405", t);
    type(&sh, "17122026", t);
    CHECK_EQ(sh.clock[0], 14);
    CHECK_EQ(sh.clock[1], 5);
    CHECK_EQ(sh.clock[2], 17);
    CHECK_EQ(sh.clock[3], 12);
    CHECK_EQ(sh.clock[4], 2026);
    /* Up and Down wrap within a part; the day stays within its month. */
    press(&sh, OS_KEY_LEFT, t);
    press(&sh, OS_KEY_LEFT, t);
    press(&sh, OS_KEY_UP, t);
    CHECK_EQ(sh.clock[2], 18);
    for (int i = 0; i < 14; i++)
        press(&sh, OS_KEY_UP, t);
    CHECK_EQ(sh.clock[2], 1);
    press(&sh, OS_KEY_DOWN, t);
    CHECK_EQ(sh.clock[2], 31);
    press(&sh, OS_KEY_RIGHT, t);
    for (int i = 0; i < 10; i++)
        press(&sh, OS_KEY_DOWN, t);
    CHECK_EQ(sh.clock[3], 2);
    CHECK_EQ(sh.clock[2], 28);
    for (int i = 0; i < 10; i++)
        press(&sh, OS_KEY_UP, t);
    press(&sh, OS_KEY_LEFT, t);
    type(&sh, "17", t);
    press(&sh, OS_KEY_ENTER, t);
    CHECK(!sh.edit);
    CHECK(sh.clock_known);
    /* 14:05 in Warsaw in winter is 13:05 UTC. */
    link_request_t r;
    CHECK_EQ(asked(&sh, &r), LINK_CLOCK);
    CHECK_EQ(r.utc, NOON_UTC / 1000000);
    CHECK_EQ(asked(&sh, NULL), -1);
    CHECK_EQ(sh.utc + t, NOON_UTC);

    /* The zone moves the time shown, not the clock. */
    press(&sh, OS_KEY_DOWN, t);
    press(&sh, OS_KEY_ENTER, t);
    CHECK_EQ(page(&sh), 7);
    CHECK_EQ(row(&sh), 0);
    type(&sh, "lond", t);
    CHECK_EQ(sh.screen, SHELL_SEARCH);
    CHECK(sh.cities);
    press(&sh, OS_KEY_ENTER, t);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    CHECK_EQ(page(&sh), 3);
    CHECK_EQ(sh.settings.city, city_find(NULL, "London", 0));
    CHECK(shell_changed(&sh));
    CHECK_EQ(asked(&sh, NULL), -1);
    CHECK_EQ(sh.utc + t, NOON_UTC);

    /* Esc forgets what was set. */
    press(&sh, OS_KEY_UP, t);
    press(&sh, OS_KEY_ENTER, t);
    CHECK_EQ(sh.clock[0], 13);
    press(&sh, OS_KEY_UP, t);
    press(&sh, OS_KEY_ESC, t);
    CHECK(!sh.edit);
    CHECK_EQ(asked(&sh, NULL), -1);
    CHECK_EQ(sh.utc + t, NOON_UTC);

    /* A known clock with nothing changed is set again to the same minute. */
    press(&sh, OS_KEY_ENTER, t);
    press(&sh, OS_KEY_ENTER, t);
    CHECK_EQ(asked(&sh, &r), LINK_CLOCK);
    CHECK_EQ(r.utc, NOON_UTC / 1000000);

    /* With radios and the network setting the clock: Sync now instead. */
    radios(true);
    start(&sh);
    type(&sh, "time", 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.edit);
    CHECK_EQ(asked(&sh, NULL), LINK_SYNC);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.settings.automatic);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.edit, 3);
}

static void time_facts(void)
{
    shell_t sh;
    start(&sh);
    CHECK(!sh.clock_known);
    shell_time(&sh, NOON_UTC + 30 * 1000 * MS, 10 * MINUTE);
    CHECK(sh.clock_known);
    CHECK_EQ(shell_due(&sh), INT64_MIN);
    draw(&sh, 10 * MINUTE);
    CHECK_EQ(shell_due(&sh), 10 * MINUTE + 30 * 1000 * MS);
    /* The same minute again changes nothing. */
    shell_time(&sh, NOON_UTC + 40 * 1000 * MS, 10 * MINUTE + 10 * 1000 * MS);
    CHECK_EQ(shell_due(&sh), 10 * MINUTE + 30 * 1000 * MS);
    shell_time(&sh, SHELL_TIME_UNKNOWN, 11 * MINUTE);
    CHECK(!sh.clock_known);
}

static void quiet(void)
{
    shell_t sh;
    start(&sh);
    /* Without a time nothing changes by itself. With one, the next frame is at the next minute. */
    CHECK_EQ(shell_due(&sh), INT64_MAX);
    shell_time(&sh, NOON_UTC - 5 * MINUTE, 0);
    draw(&sh, 90 * 1000 * MS);
    CHECK_EQ(shell_due(&sh), 2 * MINUTE);

    /* Keys that do nothing and facts that do not change draw nothing. */
    static const uint16_t idle[] = {OS_KEY_UP,        OS_KEY_DOWN, OS_KEY_LEFT, OS_KEY_ESC,
                                    OS_KEY_BACKSPACE, ' ',         OS_KEY_TAB};
    for (size_t i = 0; i < sizeof idle / sizeof *idle; i++)
        press(&sh, idle[i], 100 * 1000 * MS);
    shell_status(&sh, 100, 0);
    shell_time(&sh, NOON_UTC - 5 * MINUTE + 100 * 1000 * MS, 100 * 1000 * MS);
    shell_go_home(&sh);
    shell_link(&sh);
    CHECK_EQ(shell_due(&sh), 2 * MINUTE);
    shell_status(&sh, 99, 0);
    CHECK_EQ(shell_due(&sh), INT64_MIN);

    /* Search shows no clock and nothing moves: no frame until something happens. */
    type(&sh, "m", 0);
    draw(&sh, 0);
    CHECK_EQ(shell_due(&sh), INT64_MAX);
    shell_status(&sh, 50, 2);
    CHECK_EQ(shell_due(&sh), INT64_MAX);

    /* A moving launcher needs every frame until it settles. */
    shell_go_home(&sh);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    draw(&sh, 100 * MS);
    CHECK_EQ(shell_due(&sh), INT64_MIN);
    draw(&sh, 2000 * MS);
    CHECK_EQ(shell_due(&sh), MINUTE);

    /* After an app the whole screen is drawn again. */
    shell_redraw(&sh);
    CHECK_EQ(shell_due(&sh), INT64_MIN);
}

/* Settings that are not done start the first start, also after a loss of power half way. */
static shell_settings_t fresh(void)
{
    shell_settings_t s = set_up;
    s.done = false;
    return s;
}

static void language_step(shell_t *sh, const char *code)
{
    CHECK_EQ(sh->screen, SHELL_SETUP);
    CHECK_EQ(sh->step, 0);
    while (strcmp(sh->settings.language, code) && row(sh) == 0)
        press(sh, OS_KEY_DOWN, 0);
    press(sh, OS_KEY_ENTER, 0);
    CHECK(!strcmp(sh->settings.language, code));
}

static const char *const NEAR[] = {"*Home", "Cafe", "*Office"};

/* Language, a network and its password, the zone, the keys. */
static void walk_straight(void)
{
    shell_t sh;
    shell_settings_t s = fresh();
    radios(true);
    near(NEAR, 3);
    start_with(&sh, &s);
    CHECK_EQ(row(&sh), 0);
    CHECK(!shell_typing(&sh));
    /* Down to Polish, which changes the language at once. */
    press(&sh, OS_KEY_DOWN, 0);
    CHECK(!strcmp(sh.settings.language, "en"));
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!strcmp(sh.settings.language, "pl"));
    CHECK(shell_changed(&sh));
    CHECK_EQ(sh.step, 1);
    CHECK_EQ(asked(&sh, NULL), LINK_SCAN);
    CHECK_EQ(row(&sh), 0);
    draw(&sh, 0);

    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.edit, 1);
    CHECK(shell_typing(&sh));
    type(&sh, "tajne has", 0);
    press(&sh, 0x142, 0); /* ł */
    type(&sh, "o", 0);
    /* A typo fixed in the middle: the cursor moves with Left and Right. */
    for (int i = 0; i < 6; i++)
        press(&sh, OS_KEY_LEFT, 0);
    type(&sh, "e", 0);
    CHECK(!strcmp(sh.field, "tajnee hasło"));
    press(&sh, OS_KEY_BACKSPACE, 0);
    CHECK(!strcmp(sh.field, "tajne hasło"));
    draw(&sh, 0);
    press(&sh, OS_KEY_ENTER, 0);
    link_request_t r;
    CHECK_EQ(asked(&sh, &r), LINK_JOIN);
    CHECK(named(&r.name, "Home"));
    CHECK(!strcmp(r.password, "tajne hasło"));
    /* While it connects only Esc does something. */
    type(&sh, "x", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!strcmp(sh.field, "tajne hasło"));
    CHECK_EQ(asked(&sh, NULL), -1);
    link.wifi.state = LINK_CONNECTING;
    shell_link(&sh);
    CHECK_EQ(sh.edit, 1);
    link.wifi.state = LINK_ONLINE;
    link.wifi.known[0] = name("Home");
    link.wifi.known_count = 1;
    link.wifi.connected = 0;
    shell_link(&sh);
    /* Joined: the password is gone from the shell. */
    CHECK(wiped(&sh));
    CHECK(!sh.edit);
    CHECK_EQ(sh.step, 4);

    /* The network set the clock: the guess from the language comes first, with a question. */
    shell_time(&sh, NOON_UTC, 0);
    CHECK_EQ(sh.guess, 0);
    CHECK_EQ(row(&sh), 0);
    draw(&sh, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(city_same_zone(sh.settings.city, 0));
    CHECK(sh.settings.city != 0);
    CHECK_EQ(sh.step, 5);
    CHECK(!sh.settings.done);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.settings.done);
    CHECK(shell_changed(&sh));
    CHECK_EQ(sh.screen, SHELL_HOME);
    CHECK_EQ(asked(&sh, NULL), -1);
}

/* Without a network the date and time come before the zone, which keeps that wall time. */
static void walk_without_wifi(void)
{
    shell_t sh;
    shell_settings_t s = fresh();
    radios(true);
    near(NEAR, 3);
    start_with(&sh, &s);
    language_step(&sh, "en");
    drain(&sh);
    for (int i = 0; i < 5; i++)
        press(&sh, OS_KEY_DOWN, 0);
    CHECK_EQ(row(&sh), 3);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.step, 3);
    CHECK_EQ(sh.edit, 3);
    type(&sh, "140517122026", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.step, 4);
    link_request_t r;
    CHECK_EQ(asked(&sh, &r), LINK_CLOCK);
    /* English guesses London: 14:05 there. */
    CHECK_EQ(sh.guess, city_of_country("GB"));
    CHECK_EQ(r.utc * 1000000, NOON_UTC + 60 * MINUTE);
    /* Warsaw instead: still 14:05 on the clock, so an hour less in UTC. */
    type(&sh, "warsaw", 0);
    CHECK_EQ(sh.found_count, 1);
    CHECK_EQ(sh.found[0], 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.step, 5);
    CHECK_EQ(asked(&sh, &r), LINK_CLOCK);
    CHECK_EQ(r.utc * 1000000, NOON_UTC);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.screen, SHELL_HOME);
    CHECK_EQ(sh.settings.city, 0);

    /* Without radios at all: language, date and time, zone, keys. Everything after the language
     * passes with Enter, and an untouched clock stays unknown. */
    radios(false);
    start_with(&sh, &s);
    language_step(&sh, "en");
    CHECK_EQ(sh.step, 3);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.clock_known);
    CHECK_EQ(asked(&sh, NULL), -1);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.screen, SHELL_HOME);
}

/* A wrong password stays to be fixed, twice, then the network goes out of reach. */
static void walk_wrong_password(void)
{
    shell_t sh;
    shell_settings_t s = fresh();
    radios(true);
    near(NEAR, 3);
    start_with(&sh, &s);
    language_step(&sh, "en");
    drain(&sh);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.edit, 1);
    type(&sh, "guess", 0);
    for (int attempt = 0; attempt < 2; attempt++) {
        press(&sh, OS_KEY_ENTER, 0);
        link_request_t r;
        CHECK_EQ(asked(&sh, &r), LINK_JOIN);
        CHECK(named(&r.name, "Office"));
        link.wifi.state = LINK_FAILED;
        link.wifi.reason = LINK_WRONG_PASSWORD;
        shell_link(&sh);
        CHECK_EQ(sh.joining, 2 + LINK_WRONG_PASSWORD);
        CHECK(!strcmp(sh.field, attempt ? "guess!" : "guess"));
        draw(&sh, 0);
        type(&sh, "!", 0);
        link.wifi.state = LINK_SEARCHING;
    }
    /* Joined, then the connection is lost before the shell hears of it. */
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_JOIN);
    link.wifi.state = LINK_FAILED;
    link.wifi.reason = LINK_OUT_OF_REACH;
    shell_link(&sh);
    CHECK_EQ(sh.edit, 1);
    CHECK_EQ(sh.joining, 2 + LINK_OUT_OF_REACH);
    draw(&sh, 0);
    /* Esc while it connects stops it, and the password stays. */
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_JOIN);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_STOP);
    CHECK_EQ(sh.edit, 1);
    CHECK(!strcmp(sh.field, "guess!!"));
    /* Esc again goes back to the list, and the same network keeps what was typed. */
    press(&sh, OS_KEY_ESC, 0);
    CHECK(!sh.edit);
    CHECK_EQ(sh.step, 1);
    CHECK_EQ(row(&sh), 2);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!strcmp(sh.field, "guess!!"));
    /* Another network starts empty. */
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(wiped(&sh));
}

/* Esc goes one step back from every step and keeps what was chosen. */
static void walk_back(void)
{
    shell_t sh;
    shell_settings_t s = fresh();
    radios(true);
    near(NEAR, 3);
    start_with(&sh, &s);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.step, 0);
    CHECK_EQ(sh.screen, SHELL_SETUP);
    language_step(&sh, "pl");
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.step, 0);
    CHECK_EQ(row(&sh), 1);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    type(&sh, "abc", 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.step, 1);
    CHECK_EQ(row(&sh), 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!strcmp(sh.field, "abc"));
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.step, 3);
    type(&sh, "09", 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.step, 1);
    CHECK_EQ(row(&sh), 3);
    press(&sh, OS_KEY_ENTER, 0);
    type(&sh, "09", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.step, 4);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.step, 5);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.step, 4);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.step, 3);
    CHECK_EQ(sh.clock[0], 9);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.step, 1);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.step, 0);
    CHECK(!strcmp(sh.settings.language, "pl"));

    /* A restart before the end starts from the language again, and G0 does the same. */
    start_with(&sh, &sh.settings);
    CHECK_EQ(sh.step, 0);
    CHECK_EQ(row(&sh), 1);
    press(&sh, OS_KEY_ENTER, 0);
    shell_go_home(&sh);
    CHECK_EQ(sh.screen, SHELL_SETUP);
    CHECK_EQ(sh.step, 0);
}

/* The list of networks changes under the selection, and empties. */
static void walk_changing_list(void)
{
    shell_t sh;
    shell_settings_t s = fresh();
    radios(true);
    near(NULL, 0);
    start_with(&sh, &s);
    language_step(&sh, "en");
    /* Nothing yet: a line that it looks, and the way on without Wi-Fi. */
    CHECK_EQ(row(&sh), 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.step, 1);
    draw(&sh, 0);
    near(NEAR, 3);
    shell_link(&sh);
    CHECK_EQ(row(&sh), 0);
    press(&sh, OS_KEY_DOWN, 0);
    static const char *const moved[] = {"Office", "New", "Cafe", "*Home"};
    near(moved, 4);
    shell_link(&sh);
    CHECK_EQ(row(&sh), 2);
    near(NULL, 0);
    shell_link(&sh);
    CHECK_EQ(row(&sh), 0);
    near(moved, 4);
    shell_link(&sh);
    CHECK_EQ(row(&sh), 2);
    /* The last row stays the last one. */
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK_EQ(row(&sh), 4);
    near(NEAR, 3);
    shell_link(&sh);
    CHECK_EQ(row(&sh), 3);
    /* A network that went away: the selection goes on from where it was. */
    press(&sh, OS_KEY_UP, 0);
    near(NEAR, 2);
    shell_link(&sh);
    CHECK(row(&sh) < 3);
    /* An open network joins without a password field. */
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_DOWN, 0);
    drain(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.unlocked);
    CHECK(!shell_typing(&sh));
    link_request_t r;
    CHECK_EQ(asked(&sh, &r), LINK_JOIN);
    CHECK(named(&r.name, "Cafe"));
    CHECK(!r.password[0]);
}

/* Wi-Fi and Bluetooth in settings: known networks, forgetting, pairing. */
static void radio_pages(void)
{
    shell_t sh;
    start(&sh);
    link.wifi.known_count = 3;
    link.wifi.known[0] = name("Work");
    link.wifi.known[1] = name("Home");
    link.wifi.known[2] = name("Phone");
    link.wifi.connected = 1;
    link.wifi.state = LINK_ONLINE;
    type(&sh, "wi", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(page(&sh), 1);
    /* The switch, the connected network first, the others, Add a network. */
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open);
    CHECK_EQ(sh.dialog.selected, 1);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    link_request_t r;
    CHECK_EQ(asked(&sh, &r), LINK_FORGET);
    CHECK(named(&r.name, "Home"));
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, &r), LINK_JOIN);
    CHECK(named(&r.name, "Work"));
    CHECK(!r.password[0]);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(page(&sh), 6);
    CHECK_EQ(asked(&sh, NULL), LINK_SCAN);
    near(NEAR, 3);
    shell_link(&sh);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.edit, 2);
    type(&sh, "Hidden", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.edit, 1);
    CHECK(named(&sh.network, "Hidden"));
    type(&sh, "pass", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, &r), LINK_JOIN);
    CHECK(named(&r.name, "Hidden"));
    CHECK(!strcmp(r.password, "pass"));
    link.wifi.known[3] = name("Hidden");
    link.wifi.known_count = 4;
    link.wifi.connected = 3;
    shell_link(&sh);
    /* Joined from Add a network: back on the Wi-Fi page. */
    CHECK(!sh.edit);
    CHECK_EQ(page(&sh), 1);
    CHECK(wiped(&sh));
    /* The switch. */
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, &r), LINK_WIFI);
    CHECK(!r.on);
    link.wifi.on = false;
    shell_link(&sh);
    CHECK_EQ(row(&sh), 0);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK_EQ(row(&sh), 0);

    /* Bluetooth: devices without names go by their place, and forget by it too. */
    shell_go_home(&sh);
    link.bluetooth.count = 2;
    link.bluetooth.devices[1] = name("Keys");
    type(&sh, "blue", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(page(&sh), 2);
    draw(&sh, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open);
    CHECK_EQ(sh.dialog.selected, 0);
    draw(&sh, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, &r), LINK_FORGET_DEVICE);
    CHECK_EQ(r.device, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, NULL), -1);
    /* Pairing shows the code, and ends when a device paired. */
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_PAIR);
    CHECK_EQ(sh.edit, 4);
    link.bluetooth.pairing = true;
    link.bluetooth.code = 482913;
    shell_link(&sh);
    draw(&sh, 0);
    link.bluetooth.pairing = false;
    link.bluetooth.count = 3;
    shell_link(&sh);
    CHECK(!sh.edit);
    /* Pairing that cannot start says why and stays. */
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    drain(&sh);
    link.bluetooth.failed = true;
    link.bluetooth.reason = LINK_FULL;
    shell_link(&sh);
    CHECK_EQ(sh.edit, 4);
    draw(&sh, 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK(!sh.edit);
    CHECK_EQ(asked(&sh, NULL), LINK_PAIR_STOP);

    /* This device: erase asks first, with Keep selected. */
    shell_go_home(&sh);
    type(&sh, "this", 0);
    press(&sh, OS_KEY_ENTER, 0);
    for (int i = 0; i < 6; i++)
        press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open);
    CHECK_EQ(sh.dialog.selected, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, NULL), -1);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_ERASE);
}

/* Settings 3 pages deep at most, Esc one page back with the row kept. */
static void depth(void)
{
    shell_t sh;
    start(&sh);
    type(&sh, "time", 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.depth, 3);
    CHECK_EQ(page(&sh), 7);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.depth, 2);
    CHECK_EQ(row(&sh), 2);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(row(&sh), ROW_TIME);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(page(&sh), 4);
    /* A language applies at once and goes back. */
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!strcmp(sh.settings.language, "pl"));
    CHECK(shell_changed(&sh));
    CHECK_EQ(sh.depth, 2);
}

static uint16_t scripted(char c)
{
    switch (c) {
    case 'R':
        return OS_KEY_RIGHT;
    case 'L':
        return OS_KEY_LEFT;
    case 'E':
        return OS_KEY_ENTER;
    case 'D':
        return OS_KEY_DOWN;
    case 'X':
        return OS_KEY_ESC;
    }
    return (uint16_t)c;
}

/* G0 from every screen, also with a dialog, an editor or a password half typed. `d` opens a
 * dialog. */
static void home_from_everywhere(void)
{
    static const char *const scripts[] = {
        "",         "R",      "Rx",       "RLE",          "RLEDE",       "REd",
        "Rxd",      "wiE",    "wiEDE",    "wiEDDDE",      "wiEDDDEDDDE", "wiEDDDEDE",
        "blueEDDE", "timeEE", "timeEDDE", "thisEDDDDDDE",
    };
    for (size_t i = 0; i < sizeof scripts / sizeof *scripts; i++) {
        shell_t sh;
        start(&sh);
        near(NEAR, 3);
        link.bluetooth.count = 1;
        for (const char *p = scripts[i]; *p; p++) {
            if (*p == 'd')
                shell_refuse(&sh, &missing);
            else
                press(&sh, scripted(*p), 0);
        }
        type(&sh, "pa", 0);
        draw(&sh, 0);
        drain(&sh);
        shell_go_home(&sh);
        CHECK_EQ(sh.screen, SHELL_HOME);
        CHECK(!sh.dialog_open);
        CHECK(!sh.edit);
        CHECK(wiped(&sh));
        CHECK(!shell_typing(&sh));
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    }
    /* Joining stops. */
    shell_t sh;
    start(&sh);
    near(NEAR, 3);
    type(&sh, "wi", 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    type(&sh, "x", 0);
    drain(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_JOIN);
    shell_go_home(&sh);
    CHECK_EQ(asked(&sh, NULL), LINK_STOP);
}

static uint32_t seed = 12345;

static uint32_t rnd(uint32_t n)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) % n;
}

/* A name from the air: empty, full, with a zero or with broken UTF-8. */
static link_name_t broken(void)
{
    static const char *const names[] = {
        "",
        "a",
        "Żółw",
        "\xff\xfe",
        "\xc5",
        "x\0y",
        "\xe2\x80",
        "0123456789abcdef0123456789abcdef",
        "ŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻ",
        "\x01\x1f\x7f",
    };
    static const uint8_t lens[] = {0, 1, 7, 2, 1, 3, 2, 32, 32, 3};
    int i = (int)rnd(sizeof lens);
    link_name_t n = {lens[i], {0}};
    memcpy(n.bytes, names[i], lens[i]);
    if (rnd(4) == 0)
        for (int k = 0; k < LINK_NAME_MAX; k++)
            n.bytes[k] = (char)rnd(256);
    return n;
}

/* Facts that change within what link.h allows. */
static void shake(void)
{
    link.wifi.on = rnd(4);
    link.wifi.state = (uint8_t)rnd(5);
    link.wifi.reason = (uint8_t)rnd(6);
    link.wifi.near_count = (uint8_t)(rnd(3) ? rnd(LINK_NEAR_MAX + 1) : 0);
    for (int i = 0; i < link.wifi.near_count; i++)
        link.wifi.near[i] = (link_network_t){broken(), (uint8_t)(1 + rnd(3)), rnd(2)};
    link.wifi.known_count = (uint8_t)rnd(LINK_KNOWN_MAX + 1);
    for (int i = 0; i < link.wifi.known_count; i++)
        link.wifi.known[i] = rnd(3) || !link.wifi.near_count ? broken() : link.wifi.near[0].name;
    link.wifi.connected =
        (int8_t)(link.wifi.known_count ? (int)rnd(link.wifi.known_count + 1) - 1 : -1);
    static const char countries[3][3] = {"PL", "ZZ", ""};
    memcpy(link.wifi.country, countries[rnd(3)], 3);
    link.bluetooth.on = rnd(4);
    link.bluetooth.pairing = rnd(2);
    link.bluetooth.failed = rnd(4) == 0;
    link.bluetooth.reason = (uint8_t)rnd(6);
    link.bluetooth.count = (uint8_t)rnd(LINK_DEVICES_MAX + 1);
    for (int i = 0; i < LINK_DEVICES_MAX; i++)
        link.bluetooth.devices[i] = rnd(2) ? broken() : (link_name_t){0, {0}};
    link.bluetooth.connected =
        (int8_t)(link.bluetooth.count ? (int)rnd(link.bluetooth.count + 1) - 1 : -1);
    link.bluetooth.code = rnd(3) ? (int32_t)rnd(1000000) : -1;
    link.synced = rnd(2) ? 0 : (int64_t)rnd(1u << 31);
    link.flash_free = (int32_t)rnd(1u << 22);
    link.card_free = rnd(2) ? LINK_NO_CARD : (int32_t)rnd(1u << 31);
}

/* Random keys and facts at random times, from a first start on. After each frame the layer is
 * what a fresh drawing gives, and columns outside what has to be sent did not change. */
static void random_keys(void)
{
    static const uint16_t codes[] = {OS_KEY_UP,     OS_KEY_DOWN, OS_KEY_LEFT,  OS_KEY_RIGHT,
                                     OS_KEY_ENTER,  OS_KEY_ESC,  OS_KEY_TAB,   OS_KEY_BACKSPACE,
                                     OS_KEY_DELETE, ' ',         'a',          'e',
                                     'm',           'o',         's',          'z',
                                     'Q',           '~',         '1',          '9',
                                     0x105,         0x17b,       OS_KEY_ENTER, OS_KEY_DOWN};
    static uint8_t before[sizeof layer], clean[sizeof layer];
    shell_t sh;
    shell_settings_t s = fresh();
    radios(true);
    start_with(&sh, &s);
    int failures = test_failures;
    int64_t now = 0;
    int frames = 0, setups = 0;
    for (int i = 0; i < 100000; i++) {
        switch (rnd(8)) {
        case 0:
            now += (int64_t)rnd(1u << 30) * 100;
            break;
        case 1:
            now += rnd(400) * MS;
            break;
        default:
            now += rnd(30) * MS;
        }
        uint32_t what = rnd(1000);
        if (what < 5) {
            shell_go_home(&sh);
        } else if (what < 25) {
            shell_status(&sh, (uint8_t)rnd(101), (uint8_t)rnd(4));
        } else if (what < 35) {
            shell_time(&sh, rnd(2) ? SHELL_TIME_UNKNOWN : NOON_UTC + (int64_t)rnd(1u << 30) * 1000,
                       now);
        } else if (what < 80) {
            shake();
            shell_link(&sh);
        } else if (what < 82) {
            /* A restart, sometimes before the first start is done. */
            shell_settings_t again = sh.settings;
            again.done = rnd(2);
            setups += !again.done;
            config.radios = rnd(4);
            start_with(&sh, &again);
        } else {
            key(&sh, codes[rnd(sizeof codes / sizeof *codes)], (os_key_kind_t)rnd(3), now);
        }
        if (shell_open(&sh) >= 0)
            shell_refuse(&sh, &missing);
        CHECK(sh.asked_count < SHELL_ASKED_MAX);
        link_request_t r;
        while (shell_request(&sh, &r)) {
            CHECK(r.ask <= LINK_TEST_VERSIONS);
            CHECK(r.ask == LINK_JOIN || !r.password[0]);
            CHECK(r.device < LINK_DEVICES_MAX);
        }
        shell_changed(&sh);

        CHECK(sh.screen <= SHELL_SETUP);
        CHECK(sh.launcher.target >= 0 && sh.launcher.target < 12);
        CHECK(sh.settings.brightness >= 1 && sh.settings.brightness <= 10);
        CHECK(sh.settings.volume <= 10 && sh.settings.screen_off <= 4);
        CHECK(city_name(NULL, sh.settings.city));
        CHECK(sh.depth <= SHELL_DEPTH);
        CHECK(sh.found_selected <= sh.found_count && sh.typed_len <= SHELL_TYPED_MAX);
        CHECK(strlen(sh.typed) == sh.typed_len);
        CHECK(sh.field_len <= LINK_PASSWORD_MAX && sh.cursor <= sh.field_len);
        CHECK(strlen(sh.field) <= sh.field_len);
        CHECK(sh.screen != SHELL_SEARCH || sh.typed_len > 0);
        CHECK((sh.screen == SHELL_SETTINGS || sh.screen == SHELL_SETUP) || !sh.edit);
        if (test_failures > failures)
            break;

        if (i % 16 || shell_due(&sh) > now)
            continue;
        frames++;
        memcpy(before, layer, sizeof layer);
        shell_t copy = sh;
        gfx_surface_t s2 = draw_into(&sh, layer, now);
        memset(clean, 0, sizeof clean);
        copy.drawn_x0 = 0;
        copy.drawn_x1 = GFX_W;
        draw_into(&copy, clean, now);
        CHECK(!memcmp(layer, clean, sizeof layer));
        CHECK(s2.dirty_x0 % 8 == 0 && s2.dirty_x1 % 8 == 0);
        for (int y = 0; y < GFX_H; y++) {
            int at = y * GFX_STRIDE_WHITE4(GFX_W);
            for (int x = 0; x < GFX_W; x += 2)
                if (x < s2.dirty_x0 || x >= s2.dirty_x1)
                    CHECK(layer[at + x / 2] == before[at + x / 2]);
        }
    }
    printf("%d random frames, %d first starts\n", frames, setups);
    CHECK(frames > 3000);
    config.radios = true;
}

int main(void)
{
    launcher_wraps();
    redirects();
    opens();
    searches();
    typos();
    polish();
    steps();
    clock_by_hand();
    time_facts();
    quiet();
    walk_straight();
    walk_without_wifi();
    walk_wrong_password();
    walk_back();
    walk_changing_list();
    radio_pages();
    depth();
    home_from_everywhere();
    random_keys();
    TEST_END();
}
