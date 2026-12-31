/* The system screens driven by scripts of keys with times, and facts of the radios that change
 * under them. */
#include <math.h>
#include <string.h>

#include "shell/cities.h"
#include "shell/shell.h"
#include "../components/shell/src/find.h"
#include "test.h"
#include "ui/picture.h"

#define MS     1000LL
#define MINUTE (60 * 1000 * MS)
/* 17 December 2026, 13:05 UTC, which is 14:05 in Warsaw. */
#define NOON_UTC ((int64_t)(city_days(2026, 12, 17) * 1440 + 13 * 60 + 5) * MINUTE)

enum { ROW_BRIGHTNESS = 2, ROW_TIME = 5, ROW_DEVICE = 7 }; /* Rows of the main page, with radios. */
enum { ROW_FOUND = SHELL_ROWS + 2 }; /* The same in a search, which counts the two hidden rows. */
enum { ROW_FOUND_LOW = ROW_FOUND + 2 };  /* Below "Notifications" and "Screen lock", hidden here. */
enum { EDIT_DRIVE = 7, EDIT_GUEST }; /* The screen of the USB drive in sh->edit. */

/* By name: Calculator, Clock, Files, Music, Notes, Recorder, Remote, Snake, Terminal, Weather,
 * Żółty kot, then the shell's Store and Settings. */
static const char *const apps[11] = {"Clock",    "Weather", "Files",      "Music",
                                     "Notes",    "Snake",   "Calculator", "Terminal",
                                     "Recorder", "Remote",  "Żółty kot"};

static void app(int i, const char *language, shell_app_t *out)
{
    (void)language;
    static char ids[11][LIVE_ID];
    strncpy(ids[i], apps[i], LIVE_ID);
    *out = (shell_app_t){apps[i], apps[i], gfx_icon_clock.data, 0, ids[i]};
}

static link_t link;
static live_play_t playing;
static shell_config_t config = {app, 11, true, true, true, true, "0.1.0", &link, &playing, NULL, NULL, NULL, NULL, NULL};
static const shell_settings_t set_up = {
    "en", 7, 5, 1, 0, true, true, true, true, true, 0, false, SHELL_ICONS_CLASSIC};
static const ui_dialog_t missing = {"Not here yet", "Later.", {"Close", "OK"}, 1, false};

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
    CHECK(scene.white == pixels || (sh->over >= 0 && !scene.white));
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
    config.wifi = config.bluetooth = config.store = config.portal = on;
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
    CHECK_EQ(sh.launcher.target, 12);
    /* The row moves on from where it was, a whole turn later. */
    CHECK(fabsf(position(&sh, 1000 * MS) - 13) < 1e-4f);
    CHECK(position(&sh, 1100 * MS) < 13 && position(&sh, 1100 * MS) > 12);
    CHECK_EQ(position(&sh, 3000 * MS), 12);
    press(&sh, OS_KEY_RIGHT, 3000 * MS);
    press(&sh, OS_KEY_RIGHT, 3000 * MS);
    CHECK_EQ(sh.launcher.target, 1);
    CHECK(fabsf(position(&sh, 3000 * MS) + 1) < 1e-4f);

    /* Held: every repeat moves on, and the target never leaves the row. */
    for (int i = 0; i < 27; i++) {
        key(&sh, OS_KEY_LEFT, i ? OS_REPEAT : OS_PRESS, 4000 * MS + i * 90 * MS);
        CHECK(sh.launcher.target >= 0 && sh.launcher.target < 13);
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

static void volume_shortcuts(void)
{
    shell_t sh;
    shell_settings_t settings = set_up;
    settings.volume = 0;
    radios(true);
    start_with(&sh, &settings);
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK(shell_key(&sh, (os_key_t){'M', OS_FN, OS_PRESS}, 0));
    key(&sh, 'M', OS_RELEASE, 0);
    CHECK_EQ(sh.settings.volume, 5);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    type(&sh, "cl", 0);
    CHECK_EQ(sh.screen, SHELL_SEARCH);
    CHECK(shell_key(&sh, (os_key_t){'=', OS_FN, OS_PRESS}, 0));
    key(&sh, '=', OS_REPEAT, 0);
    key(&sh, '=', OS_RELEASE, 0);
    CHECK_EQ(sh.settings.volume, 7);
    CHECK(!strcmp(sh.typed, "cl"));
    shell_refuse(&sh, &missing);
    CHECK(shell_key(&sh, (os_key_t){'m', OS_FN, OS_PRESS}, 0));
    key(&sh, 'm', OS_RELEASE, 0);
    CHECK(sh.dialog_open && !sh.settings.volume);
    press(&sh, OS_KEY_ESC, 0);
    shell_over(&sh, 0);
    CHECK(!shell_volume_shortcut(&sh, (os_key_t){OS_KEY_ENTER, OS_FN, OS_PRESS}));
    CHECK(!shell_volume_shortcut(&sh, (os_key_t){'m', 0, OS_PRESS}));
    CHECK(shell_volume_shortcut(&sh, (os_key_t){'m', OS_FN, OS_PRESS}));
    CHECK(!shell_key(&sh, (os_key_t){'m', 0, OS_PRESS}, 0));
    CHECK(!shell_key(&sh, (os_key_t){'m', OS_FN, OS_RELEASE}, 0));
    CHECK(!shell_key(&sh, (os_key_t){'=', 0, OS_PRESS}, 0));
    CHECK(!shell_key(&sh, (os_key_t){'=', OS_FN, OS_REPEAT}, 0));
    CHECK(!shell_key(&sh, (os_key_t){'=', OS_FN, OS_RELEASE}, 0));
    CHECK_EQ(sh.settings.volume, 0);
    CHECK(shell_key(&sh, (os_key_t){'m', OS_FN, OS_PRESS}, 0));
    CHECK(shell_volume_shortcut(&sh, (os_key_t){'m', 0, OS_REPEAT}));
    CHECK(shell_key(&sh, (os_key_t){'m', 0, OS_REPEAT}, 0));
    CHECK(shell_key(&sh, (os_key_t){'m', 0, OS_RELEASE}, 0));
    CHECK_EQ(sh.settings.volume, 7);
    CHECK(shell_key(&sh, (os_key_t){'-', OS_FN, OS_PRESS}, 0));
    for (int i = 0; i < 7; i++)
        CHECK(shell_key(&sh, (os_key_t){'-', 0, OS_REPEAT}, 0));
    CHECK(shell_key(&sh, (os_key_t){'-', 0, OS_RELEASE}, 0));
    CHECK_EQ(sh.settings.volume, 0);
    CHECK(shell_key(&sh, (os_key_t){'m', OS_FN, OS_PRESS}, 0));
    CHECK(shell_key(&sh, (os_key_t){'m', 0, OS_RELEASE}, 0));
    CHECK_EQ(sh.settings.volume, 1);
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

static void icon_style(int style)
{
    shell_t sh;
    start(&sh);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    gfx_surface_t s;
    gfx_scene_t scene;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(&sh, &s, &scene, 2000 * MS);
    CHECK(!scene.sprite_count && !sh.coloured);

    /* Switch styles in Settings and return to the same tile. */
    uint32_t selected = sh.selected_id;
    press(&sh, OS_KEY_ENTER, 2000 * MS);
    for (int i = 0; i < 4; i++)
        press(&sh, OS_KEY_DOWN, 2000 * MS);
    press(&sh, OS_KEY_ENTER, 2000 * MS);
    for (int i = 0; i < 4; i++)
        press(&sh, OS_KEY_DOWN, 2000 * MS);
    for (int i = 0; i < style; i++)
        press(&sh, OS_KEY_ENTER, 2000 * MS);
    CHECK(sh.settings.icon_style == style && shell_changed(&sh));
    press(&sh, OS_KEY_ESC, 2000 * MS);
    press(&sh, OS_KEY_ESC, 2000 * MS);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    CHECK_EQ(sh.selected_id, selected);
    shell_draw(&sh, &s, &scene, 4000 * MS);
    CHECK((layer[0] != 0) == (style == SHELL_ICONS_LIGHT));
    shell_refuse(&sh, &missing);
    shell_draw(&sh, &s, &scene, 4000 * MS);
    CHECK(scene.sprite_count && sh.coloured);
    CHECK(scene.sheet && scene.dim == UI_DIM);
    CHECK_EQ(s.dirty_x0, 0);
    CHECK_EQ(s.dirty_x1, GFX_W);
    press(&sh, OS_KEY_ESC, 4000 * MS);
    press(&sh, OS_KEY_ESC, 4000 * MS);
    shell_draw(&sh, &s, &scene, 5000 * MS);
    CHECK_EQ(layer[0], 0);
    CHECK(!scene.sprite_count && !sh.coloured);
    CHECK_EQ(s.dirty_x0, 0);
    CHECK_EQ(s.dirty_x1, GFX_W);
}

static void open_shop(shell_t *sh, const link_app_t *shop, int count)
{
    start(sh);
    press(sh, OS_KEY_ENTER, 0);
    press(sh, OS_KEY_LEFT, 0);
    press(sh, OS_KEY_LEFT, 0);
    drain(sh);
    press(sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(sh, NULL), LINK_STORE_LOOK);
    link.store = (link_store_t){.state = LINK_STORE_READY, .token = 10, .count = (uint8_t)count, .apps = shop};
    shell_link(sh);
}

static void store_says(shell_t *sh, link_store_state_t state, link_store_why_t why)
{
    link.store.state = (uint8_t)state;
    link.store.why = (uint8_t)why;
    shell_link(sh);
    draw(sh, 0);
}

/* What store.c shows, in its order there. */
enum { VIEW_SHELF, VIEW_APP, VIEW_PROGRESS, VIEW_REMOVING, VIEW_DONE, VIEW_RUN, VIEW_RESULT, VIEW_ROOM };
enum { FEATURED, UPDATES, FRESH, FIRST_CATEGORY };

/* Search uses local names, IDs and the names of the shelves, over every app at once. */
static void store_search(void)
{
    shell_t sh;
    link_request_t r;
    static const link_app_t shop[] = {
        {.id = "fishing", .name = "Wędkowanie", .summary = "", .author = "", .category = LINK_GAMES},
        {.id = "notes", .name = "Заметки", .summary = "", .author = "", .category = LINK_DAILY},
        {.id = "mail", .name = "Poczta", .summary = "", .author = "", .category = LINK_KNOWLEDGE},
        {.id = "snake", .name = "Snake", .summary = "", .author = "", .category = LINK_GAMES},
        {.id = "gamepad", .name = "Pad", .summary = "", .author = "", .category = LINK_TOOLS}};
    open_shop(&sh, shop, 5);
    CHECK_EQ(shell_text(&sh), SHELL_TEXT_BEGINS);
    type(&sh, "WED", 0);
    CHECK_EQ(shell_text(&sh), SHELL_TEXT_SEARCH);
    CHECK(sh.found_count == 1 && sh.found[0] == 0);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, 0x437, 0); /* з */
    press(&sh, 0x410, 0); /* А */
    CHECK(sh.found_count == 1 && sh.found[0] == 1);
    press(&sh, OS_KEY_BACKSPACE, 0);
    CHECK(!strcmp(sh.typed, "з"));
    press(&sh, OS_KEY_DELETE, 0);
    CHECK(!sh.typed_len && sh.screen == SHELL_STORE);
    type(&sh, "nosuch", 0);
    CHECK(!sh.found_count);
    draw(&sh, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.store.view, VIEW_SHELF);
    press(&sh, OS_KEY_ESC, 0);
    /* The app with such an ID, then the ones on such a shelf. */
    type(&sh, "game", 0);
    CHECK(sh.found_count == 3 && sh.found[0] == 4 && sh.found[1] == 3 && sh.found[2] == 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK_EQ(sh.store.row, 2);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.store.app == 0 && sh.store.view == VIEW_APP && shell_text(&sh) == SHELL_TEXT_NONE);
    CHECK(asked(&sh, NULL) < 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK(!strcmp(sh.typed, "game") && sh.found_count == 3 && sh.store.row == 2);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, &r), LINK_STORE_INSTALL);
    CHECK(r.app == 0 && r.store.token == 10);
    /* Esc on the results clears them, and once more leaves. */
    store_says(&sh, LINK_STORE_FAILED, LINK_STORE_STOPPED);
    CHECK(sh.store.view == VIEW_APP && !sh.dialog_open);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK(!sh.typed_len && sh.screen == SHELL_STORE);
    /* Typing also closes the list of shelves. */
    press(&sh, OS_KEY_LEFT, 0);
    CHECK(sh.store.menu);
    type(&sh, "m", 0);
    CHECK(!sh.store.menu && sh.typed_len == 1);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    link.store = (link_store_t){0};
}

/* The Store at an app that another one named. */
static void store_wanted(void)
{
    shell_t sh;
    link_request_t r;
    static const link_app_t shop[] = {
        {.id = "fishing", .name = "Fishing", .summary = "", .author = "", .category = LINK_GAMES, .featured = 1},
        {.id = "notes", .name = "Notes", .summary = "", .author = "", .category = LINK_DAILY},
        {.id = "clock", .name = "Clock", .summary = "", .author = "", .category = LINK_DAILY}};
    const link_store_t list = {.state = LINK_STORE_READY, .token = 10, .count = 3, .apps = shop};

    /* Nothing until the list is there, then the app, and Enter installs it. */
    start(&sh);
    link.store = (link_store_t){.state = LINK_STORE_CHECKING};
    shell_open_store(&sh, "notes");
    CHECK(sh.screen == SHELL_STORE && asked(&sh, NULL) == LINK_STORE_LOOK);
    shell_link(&sh);
    CHECK(asked(&sh, NULL) < 0);
    link.store = list;
    shell_link(&sh);
    CHECK(sh.store.app == 1 && sh.store.view == VIEW_APP);
    CHECK(shell_text(&sh) == SHELL_TEXT_NONE && asked(&sh, NULL) < 0);
    /* Behind its page is its own shelf, at its place there. */
    press(&sh, OS_KEY_ESC, 0);
    CHECK(shell_text(&sh) == SHELL_TEXT_BEGINS && sh.screen == SHELL_STORE);
    CHECK(sh.store.shelf == FIRST_CATEGORY + LINK_DAILY && sh.store.chosen[sh.store.shelf] == 1);
    shell_link(&sh); /* Only once. */
    CHECK_EQ(shell_text(&sh), SHELL_TEXT_BEGINS);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(asked(&sh, &r) == LINK_STORE_INSTALL && r.app == 1 && r.store.token == 10);

    /* Not in the source: the shelves. */
    start(&sh);
    shell_open_store(&sh, "nosuch");
    drain(&sh);
    link.store = list;
    shell_link(&sh);
    CHECK(shell_text(&sh) == SHELL_TEXT_BEGINS && asked(&sh, NULL) < 0 && sh.store.shelf == FEATURED);

    /* A name left from before does not come back with the next visit. */
    start(&sh);
    shell_open_store(&sh, "notes");
    drain(&sh);
    shell_go_home(&sh);
    open_shop(&sh, shop, 3);
    CHECK_EQ(shell_text(&sh), SHELL_TEXT_BEGINS);
    link.store = (link_store_t){0};
}

/* Moving between shelves and along them, and the list of shelves. */
static void store_shelves(void)
{
    shell_t sh;
    static link_app_t shop[] = {
        {.id = "a", .name = "Alpha", .summary = "", .author = "", .category = LINK_GAMES, .featured = 2},
        {.id = "b", .name = "Beta", .summary = "", .author = "", .category = LINK_GAMES, .featured = 1},
        {.id = "c", .name = "Gamma", .summary = "", .author = "", .category = LINK_TOOLS, .state = LINK_APP_UPDATE},
        {.id = "d", .name = "Delta", .summary = "", .author = "", .category = LINK_TOOLS, .state = LINK_APP_UPDATE,
         .card = true, .card_error = true},
        {.id = "e", .name = "Echo", .summary = "", .author = "", .category = LINK_SOUND, .fresh = true}};
    open_shop(&sh, shop, 5);
    draw(&sh, 0);
    /* Featured apps are in their own order. */
    CHECK_EQ(sh.store.shelf, FEATURED);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.store.app, 1);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK_EQ(sh.store.chosen[FEATURED], 1);
    /* A shelf without an app is passed over. An update that cannot be made is not on theirs. */
    static const uint8_t down[] = {UPDATES, FRESH, FIRST_CATEGORY + LINK_GAMES, FIRST_CATEGORY + LINK_SOUND,
                                   FIRST_CATEGORY + LINK_TOOLS, FIRST_CATEGORY + LINK_TOOLS};
    int64_t now = 0;
    for (size_t i = 0; i < sizeof down; i++) {
        key(&sh, OS_KEY_DOWN, i % 2 ? OS_REPEAT : OS_PRESS, now += 50 * MS);
        draw(&sh, now);
        CHECK_EQ(sh.store.shelf, down[i]);
    }
    press(&sh, OS_KEY_RIGHT, now); /* Delta, Gamma. */
    CHECK_EQ(sh.store.chosen[sh.store.shelf], 1);
    for (int i = 0; i < 4; i++)
        press(&sh, OS_KEY_UP, now);
    CHECK_EQ(sh.store.shelf, UPDATES);
    press(&sh, OS_KEY_RIGHT, now); /* One app alone has no tile that updates all. */
    CHECK_EQ(sh.store.chosen[UPDATES], 0);
    press(&sh, OS_KEY_UP, now);
    press(&sh, OS_KEY_UP, now);
    /* Each kept its place. */
    CHECK(sh.store.shelf == FEATURED && sh.store.chosen[FEATURED] == 1 &&
          sh.store.chosen[FIRST_CATEGORY + LINK_TOOLS] == 1);

    /* A held key stops at the first app, and one more press opens the list. */
    key(&sh, OS_KEY_LEFT, OS_REPEAT, now);
    key(&sh, OS_KEY_LEFT, OS_REPEAT, now);
    CHECK(!sh.store.chosen[FEATURED] && !sh.store.menu);
    press(&sh, OS_KEY_LEFT, now);
    CHECK(sh.store.menu);
    for (int i = 0; i < 9; i++) {
        press(&sh, OS_KEY_DOWN, now += 30 * MS);
        draw(&sh, now);
    }
    CHECK(sh.store.menu && sh.store.shelf == FIRST_CATEGORY + LINK_TOOLS);
    press(&sh, OS_KEY_LEFT, now);
    CHECK(sh.store.menu);
    press(&sh, OS_KEY_ESC, now); /* As it was. */
    CHECK(!sh.store.menu && sh.store.shelf == FEATURED && sh.screen == SHELL_STORE);
    press(&sh, OS_KEY_LEFT, now);
    press(&sh, OS_KEY_DOWN, now);
    press(&sh, OS_KEY_ENTER, now);
    CHECK(!sh.store.menu && sh.store.shelf == UPDATES && sh.store.view == VIEW_SHELF);

    /* The shelf that lost its last app gives way to the first one. */
    press(&sh, OS_KEY_ENTER, now);
    press(&sh, OS_KEY_ENTER, now);
    CHECK_EQ(asked(&sh, NULL), LINK_STORE_INSTALL);
    shop[2].state = LINK_APP_INSTALLED;
    store_says(&sh, LINK_STORE_DONE, 0);
    CHECK_EQ(sh.store.view, VIEW_DONE);
    press(&sh, OS_KEY_ESC, now);
    CHECK(sh.store.view == VIEW_SHELF && sh.store.shelf == FEATURED);

    /* Even a same-sized replacement cancels the old confirmation. */
    open_shop(&sh, shop, 5);
    sh.store.shelf = FIRST_CATEGORY + LINK_TOOLS;
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.store.app, 2);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open);
    link.store.token++;
    shell_link(&sh);
    CHECK(!sh.dialog_open && sh.store.view == VIEW_SHELF && asked(&sh, NULL) < 0);
    link.store = (link_store_t){0};
}

/* With as many apps as the signed list can have, each is on a shelf and opens from there. */
static void store_full(void)
{
    static link_app_t shop[LINK_APPS_MAX];
    static uint8_t met[LINK_APPS_MAX];
    memset(met, 0, sizeof met);
    for (int i = 0; i < LINK_APPS_MAX; i++) {
        shop[i] = (link_app_t){.summary = "", .author = "", .category = (uint8_t)(i % 9 == 8 ? 200 : i % 9)};
        snprintf(shop[i].id, sizeof shop[i].id, "app%02d", i);
        snprintf(shop[i].name, sizeof shop[i].name, "App %02d", i);
    }
    shell_t sh;
    open_shop(&sh, shop, LINK_APPS_MAX);
    int64_t now = 0;
    for (int shelf = 0; shelf < LINK_CATEGORIES; shelf++) {
        CHECK_EQ(sh.store.shelf, FIRST_CATEGORY + shelf);
        for (int place = -1; place != sh.store.chosen[sh.store.shelf];) {
            place = sh.store.chosen[sh.store.shelf];
            press(&sh, OS_KEY_ENTER, now);
            CHECK_EQ(sh.store.view, VIEW_APP);
            met[sh.store.app]++;
            press(&sh, OS_KEY_ESC, now);
            press(&sh, OS_KEY_RIGHT, now += 40 * MS);
            draw(&sh, now);
        }
        press(&sh, OS_KEY_DOWN, now);
    }
    for (int i = 0; i < LINK_APPS_MAX; i++)
        CHECK_EQ(met[i], 1);
    link.store = (link_store_t){0};
}

static bool takes(shell_t *sh, link_ask_t what, int place)
{
    link_request_t r;
    return asked(sh, &r) == (int)what && r.app == place && r.store.token == link.store.token &&
           asked(sh, NULL) < 0;
}

/* All updates in one go. What fails does not stop the rest, and what lacks room gets it here. */
static void store_updates(void)
{
    enum { A, B, C, D, BIG, SMALL, CARD, NEW };
    static const link_app_t shelf[] = {
        [A] = {.id = "a", .name = "A", .summary = "", .author = "", .size = 40000, .state = LINK_APP_UPDATE},
        [B] = {.id = "b", .name = "B", .summary = "", .author = "", .size = 90000, .state = LINK_APP_UPDATE},
        [C] = {.id = "c", .name = "C", .summary = "", .author = "", .size = 30000, .state = LINK_APP_UPDATE},
        [D] = {.id = "d", .name = "D", .summary = "", .author = "", .size = 20000, .state = LINK_APP_UPDATE},
        [BIG] = {.id = "big", .name = "Z", .summary = "", .author = "", .size = 99000, .state = LINK_APP_INSTALLED},
        [SMALL] = {.id = "small", .name = "Y", .summary = "", .author = "", .size = 9000, .state = LINK_APP_INSTALLED},
        [CARD] = {.id = "card", .name = "X", .summary = "", .author = "", .size = 500000, .state = LINK_APP_INSTALLED,
                  .card = true},
        [NEW] = {.id = "new", .name = "W", .summary = "", .author = "", .size = 500000}};
    enum { COUNT = sizeof shelf / sizeof *shelf };
    static link_app_t shop[COUNT];
    shell_t sh;

    memcpy(shop, shelf, sizeof shop);
    open_shop(&sh, shop, COUNT);
    CHECK_EQ(sh.store.shelf, UPDATES); /* The first with an app. */
    draw(&sh, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.store.view == VIEW_RUN && takes(&sh, LINK_STORE_INSTALL, A));
    draw(&sh, 0); /* Before the system has begun. */
    store_says(&sh, LINK_STORE_DOWNLOADING, 0);
    store_says(&sh, LINK_STORE_WRITING, 0);
    press(&sh, OS_KEY_ESC, 0); /* Not in the middle of the last step. */
    CHECK(asked(&sh, NULL) < 0);
    shop[A].state = LINK_APP_INSTALLED;
    store_says(&sh, LINK_STORE_DONE, 0);
    CHECK(takes(&sh, LINK_STORE_INSTALL, B));
    link.store.need_kb = 88;
    link.store.most_kb = 64;
    store_says(&sh, LINK_STORE_FAILED, LINK_STORE_NO_ROOM);
    CHECK(!sh.dialog_open && takes(&sh, LINK_STORE_INSTALL, C));
    store_says(&sh, LINK_STORE_FAILED, LINK_STORE_CUT);
    CHECK(takes(&sh, LINK_STORE_INSTALL, D));
    shop[D].state = LINK_APP_INSTALLED;
    store_says(&sh, LINK_STORE_DONE, 0);
    CHECK(sh.store.view == VIEW_RESULT && sh.store.failed && asked(&sh, NULL) < 0);
    CHECK(sh.store.why == LINK_STORE_NO_ROOM && sh.store.lacks == B);

    /* What can go is on the same storage, the largest first, and never what waits for the room. */
    press(&sh, OS_KEY_ENTER, 0);
    draw(&sh, 0);
    CHECK(sh.store.view == VIEW_ROOM && sh.found_count == 5);
    CHECK(sh.found[0] == BIG && sh.found[1] == A && sh.found[2] == C && sh.found[3] == D && sh.found[4] == SMALL);
    for (int i = 0; i < 4; i++)
        press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open && asked(&sh, NULL) < 0);
    press(&sh, OS_KEY_ENTER, 0); /* Enter at once keeps it. */
    CHECK(!sh.dialog_open && sh.store.view == VIEW_ROOM && asked(&sh, NULL) < 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(takes(&sh, LINK_STORE_REMOVE, SMALL));
    store_says(&sh, LINK_STORE_FAILED, LINK_STORE_CARD_ERROR);
    CHECK(sh.dialog_open && sh.store.view == VIEW_ROOM && sh.found_count == 5);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(takes(&sh, LINK_STORE_REMOVE, SMALL));
    shop[SMALL].state = LINK_APP_NEW;
    link.store.most_kb = 64; /* Its place is not beside the free one. */
    store_says(&sh, LINK_STORE_DONE, 0);
    CHECK(sh.store.view == VIEW_ROOM && sh.found_count == 4 && sh.store.row == 3);
    /* Back to the result and here again, where there was one more try to make. */
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.store.view, VIEW_RESULT);
    draw(&sh, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.store.view == VIEW_ROOM && !sh.store.row);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(takes(&sh, LINK_STORE_REMOVE, BIG));
    shop[BIG].state = LINK_APP_NEW;
    link.store.most_kb = 192;
    store_says(&sh, LINK_STORE_DONE, 0);
    /* Enough: what was left goes on by itself. */
    CHECK(sh.store.view == VIEW_RUN && takes(&sh, LINK_STORE_INSTALL, B));
    shop[B].state = LINK_APP_INSTALLED;
    store_says(&sh, LINK_STORE_DONE, 0);
    CHECK(takes(&sh, LINK_STORE_INSTALL, C));
    shop[C].state = LINK_APP_INSTALLED;
    store_says(&sh, LINK_STORE_DONE, 0);
    CHECK(sh.store.view == VIEW_RESULT && !sh.store.failed);
    press(&sh, OS_KEY_RIGHT, 0); /* One button. */
    CHECK_EQ(sh.store.button, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.store.view == VIEW_SHELF && sh.store.shelf == FIRST_CATEGORY && asked(&sh, NULL) < 0);

    /* Two downloads cut in a row end it, and the first button tries the rest again. */
    memcpy(shop, shelf, sizeof shop);
    open_shop(&sh, shop, COUNT);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(takes(&sh, LINK_STORE_INSTALL, A));
    shop[A].state = LINK_APP_INSTALLED;
    store_says(&sh, LINK_STORE_DONE, 0);
    drain(&sh);
    store_says(&sh, LINK_STORE_FAILED, LINK_STORE_CUT);
    CHECK(takes(&sh, LINK_STORE_INSTALL, C));
    store_says(&sh, LINK_STORE_FAILED, LINK_STORE_CUT);
    CHECK(sh.store.view == VIEW_RESULT && sh.store.why == LINK_STORE_CUT && asked(&sh, NULL) < 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.store.view == VIEW_RUN && takes(&sh, LINK_STORE_INSTALL, B));

    /* Esc ends it too. What is done stays done, and the rest waits on its shelf. */
    store_says(&sh, LINK_STORE_DOWNLOADING, 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_STORE_STOP);
    store_says(&sh, LINK_STORE_FAILED, LINK_STORE_STOPPED);
    CHECK(sh.store.view == VIEW_SHELF && sh.store.shelf == UPDATES && !sh.dialog_open && asked(&sh, NULL) < 0);
    CHECK_EQ(shop[A].state, LINK_APP_INSTALLED);
    /* The second button leaves the rest for later. */
    press(&sh, OS_KEY_ENTER, 0);
    drain(&sh);
    for (int i = 0; i < 2; i++)
        store_says(&sh, LINK_STORE_FAILED, LINK_STORE_CUT);
    drain(&sh);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.store.view == VIEW_SHELF && asked(&sh, NULL) < 0);

    /* Going home stops what runs. */
    press(&sh, OS_KEY_ENTER, 0);
    drain(&sh);
    store_says(&sh, LINK_STORE_DOWNLOADING, 0);
    shell_go_home(&sh);
    CHECK_EQ(asked(&sh, NULL), LINK_STORE_STOP);
    CHECK_EQ(asked(&sh, NULL), LINK_STORE_CLOSE);
    link.store = (link_store_t){0};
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

    /* Store and Settings are not apps to open. The store reads its list as it opens, and lets
     * it go as it closes. */
    for (int i = 0; i < 10; i++)
        press(&sh, OS_KEY_RIGHT, 0);
    drain(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(shell_open(&sh), -1);
    CHECK_EQ(sh.screen, SHELL_STORE);
    CHECK_EQ(asked(&sh, NULL), LINK_STORE_LOOK);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_STORE_CLOSE);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    CHECK_EQ(sh.launcher.target, 11);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(shell_open(&sh), -1);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    CHECK_EQ(page(&sh), 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    CHECK_EQ(sh.launcher.target, 12);
}

/* An index without apps, as the repository's is before anything is published. */
static void empty_store(void)
{
    shell_t sh;
    start(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.screen, SHELL_STORE);
    drain(&sh);
    static link_app_t none[1];
    link.store = (link_store_t){.state = LINK_STORE_READY, .apps = none};
    shell_link(&sh);
    static const uint16_t keys[] = {OS_KEY_DOWN, OS_KEY_UP, OS_KEY_ENTER, OS_KEY_RIGHT};
    for (int i = 0; i < 4; i++) {
        press(&sh, keys[i], 0);
        draw(&sh, (i + 1) * 100 * MS);
        CHECK_EQ(sh.screen, SHELL_STORE);
        CHECK_EQ(asked(&sh, NULL), -1);
    }
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_STORE_CLOSE);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    link.store = (link_store_t){0};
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
    CHECK_EQ(sh.found_count, 6);
    CHECK(!strcmp(found(&sh, 0), "Notes"));
    CHECK(!strcmp(found(&sh, 1), "Snake"));
    CHECK(!strcmp(found(&sh, 2), "Terminal"));
    CHECK_EQ(sh.found[3], SHELL_TILE_SETTINGS);
    CHECK_EQ(sh.found[4], ROW_FOUND + ROW_BRIGHTNESS);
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
    CHECK_EQ(sh.found[0], ROW_FOUND + ROW_BRIGHTNESS);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    CHECK_EQ(sh.depth, 1);
    CHECK_EQ(row(&sh), ROW_BRIGHTNESS);
    CHECK_EQ(sh.launcher.target, 12);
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

/* Comparing Cyrillic, which find.h promises. */
static void finds_cyrillic(void)
{
    CHECK_EQ(find_match("Калькулятор", "кАЛЬ"), 0);
    CHECK_EQ(find_match("Калькулятор", "тор"), 1);
    CHECK_EQ(find_match("Калькулятор", "calc"), -1);
    CHECK_EQ(find_match("ИК-пульт", "ПУЛЬТ"), 0);
    CHECK_EQ(find_match("Пароли и 2FA", "2fa"), 0);
    CHECK_EQ(find_match("Чайник", "чаиник"), -1); /* й is not и. */
    CHECK_EQ(find_match("ЧАЙНИК", "чайн"), 0);
    CHECK_EQ(find_match("Полёт", "полет"), 0);
    CHECK_EQ(find_match("ПОЛЕТ", "полёт"), 0);
    CHECK_EQ(find_match("Ёлка", "ЕЛ"), 0);
    /* Letters that look alike are not the same. */
    CHECK_EQ(find_match("Сатурн", "C"), -1);
    CHECK_EQ(find_match("Cat", "С"), -1);
    /* Those of other languages are found by themselves alone, in both cases. */
    static const char *const more[][2] = {{"і", "І"}, {"ї", "Ї"}, {"є", "Є"}, {"ґ", "Ґ"}, {"ў", "Ў"}, {"ђ", "Ђ"}, {"џ", "Џ"}};
    enum { MORE = sizeof more / sizeof *more };
    for (int i = 0; i < MORE; i++)
        for (int j = 0; j < MORE; j++) {
            CHECK_EQ(find_match(more[i][0], more[j][1]), i == j ? 0 : -1);
            CHECK_EQ(find_match(more[i][1], "и"), -1);
        }
    CHECK_EQ(find_match("Ә", "ї"), -1); /* Further Cyrillic is DEL. */
    CHECK(find_starts("Москва", "моск") && !find_starts("Москва", "осква"));
    CHECK_EQ(find_distance("Москва", "мсоква"), 1);
    CHECK_EQ(find_distance("Москва", "масква"), 1);
    CHECK_EQ(find_skip("Москва", "мос"), 6);

    static const char *const sorted[] = {"2FA", "Docker", "Wi-Fi", "Żółw", "арбуз", "Ёж", "ежи", "Жук",
                                         "Игра", "Йод", "Кот", "Часы", "Яма", "Їжак"};
    enum { SORTED = sizeof sorted / sizeof *sorted };
    for (int i = 0; i < SORTED; i++)
        for (int j = 0; j < SORTED; j++) {
            int d = find_order(sorted[i], sorted[j]);
            CHECK_EQ((d > 0) - (d < 0), (i > j) - (i < j));
        }
}

static const char *const russian[][2] = {
    {"Часы", "Clock"},     {"Тюнер", "Tuner"},          {"Калькулятор", "Calculator"}, {"Docker", "Docker"},
    {"Ёлка", "Tree"},      {"Рыбалка", "Fishing"},      {"RSS-новости", "News"},
};

static void russian_app(int i, const char *language, shell_app_t *out)
{
    (void)language;
    *out = (shell_app_t){.name = russian[i][0], .english = russian[i][1]};
}

/* The search of a device with Russian names. */
static void searches_cyrillic(void)
{
    static const uint16_t *const typed[] = {u"тюн", u"ТЮНЕР", u"елка", u"ёл", u"калк", u"новости"};
    static const uint8_t first[] = {1, 1, 4, 4, 2, 6};
    shell_t sh;
    shell_settings_t s = set_up;
    memcpy(s.language, "ru", 3);
    radios(true);
    shell_config_t c = config;
    c.app = russian_app;
    c.count = 7;
    shell_start(&sh, &c, &s);
    draw(&sh, 0);
    static const uint8_t order[] = {3, 6, 4, 2, 5, 1, 0};
    for (int i = 0; i < 7; i++)
        CHECK_EQ(sh.order[i], order[i]);
    CHECK_EQ(shell_text(&sh), SHELL_TEXT_BEGINS);
    for (int i = 0; i < 6; i++) {
        for (const uint16_t *p = typed[i]; *p; p++)
            press(&sh, *p, 0);
        CHECK_EQ(shell_text(&sh), SHELL_TEXT_SEARCH);
        CHECK(!shell_typing(&sh));
        CHECK(sh.found_count > 0);
        CHECK_EQ(sh.found[0], first[i]);
        CHECK_EQ(sh.suggestion, i == 4);
        draw(&sh, 0);
        press(&sh, OS_KEY_ESC, 0);
    }
    /* By the English name too. */
    for (int i = 0; i < 7; i++) {
        type(&sh, russian[i][1], 0);
        CHECK(sh.found_count > 0);
        CHECK_EQ(sh.found[0], i);
        press(&sh, OS_KEY_ESC, 0);
    }
    /* Backspace takes a whole letter, and as many letters fit as in Latin. */
    press(&sh, u'ч', 0);
    press(&sh, u'а', 0);
    press(&sh, OS_KEY_BACKSPACE, 0);
    CHECK(!strcmp(sh.typed, "ч"));
    for (int i = 0; i < 40; i++)
        press(&sh, u'щ', 0);
    CHECK_EQ(sh.typed_len, 2 * SHELL_TYPED_MAX);
    draw(&sh, 0);
    type(&sh, "x", 0);
    CHECK_EQ(sh.typed_len, 2 * SHELL_TYPED_MAX);
    press(&sh, OS_KEY_BACKSPACE, 0);
    type(&sh, "xx", 0);
    CHECK_EQ(sh.typed_len, 2 * SHELL_TYPED_MAX - 1);
    shell_refuse(&sh, &missing);
    CHECK_EQ(shell_text(&sh), SHELL_TEXT_NONE);
}

/* The page about the keys tells of the layouts only where there are two. */
static void keys_page(void)
{
    static uint8_t page[2][sizeof layer];
    shell_t sh;
    radios(false);
    for (int i = 0; i < 2; i++) {
        shell_settings_t s = set_up;
        s.done = false;
        memcpy(s.language, i ? "ru" : "en", 3);
        start_with(&sh, &s);
        sh.step = 5;
        draw_into(&sh, page[i], 0);
    }
    /* The last cap ends lower than in English. */
    int at = 99 * GFX_STRIDE_WHITE4(GFX_W) + 40 / 2;
    CHECK_EQ(page[0][at], 0);
    CHECK(page[1][at] != 0);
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
        {"brigthness", ROW_FOUND + ROW_BRIGHTNESS},
        {"zlty", 10},
        {"qqq", -1},
        {"calcualtor", 6},
        {"xy", -1},
        {"tmie", ROW_FOUND_LOW + ROW_TIME},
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
        CHECK_EQ(sh.found[0], ROW_FOUND + ROW_BRIGHTNESS);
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
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.settings.volume, 0);
    key(&sh, OS_KEY_ENTER, OS_REPEAT, 0);
    CHECK_EQ(sh.settings.volume, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.settings.volume, 3);

    /* The screen goes off after 30 s, 1, 2 or 5 min, or never. */
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.depth, 2);
    CHECK(!sh.settings.always_on);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK_EQ(sh.settings.brightness, 2);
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
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    shell_changed(&sh);
    CHECK(sh.settings.icon_style == SHELL_ICONS_CLASSIC);
    press(&sh, OS_KEY_LEFT, 0);
    CHECK(!shell_changed(&sh));
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK(sh.settings.icon_style == SHELL_ICONS_DARK && shell_changed(&sh));
    key(&sh, OS_KEY_RIGHT, OS_REPEAT, 0);
    CHECK(sh.settings.icon_style == SHELL_ICONS_LIGHT && shell_changed(&sh));
    key(&sh, OS_KEY_RIGHT, OS_REPEAT, 0);
    key(&sh, OS_KEY_ENTER, OS_REPEAT, 0);
    CHECK(!shell_changed(&sh));
    press(&sh, OS_KEY_LEFT, 0);
    CHECK(sh.settings.icon_style == SHELL_ICONS_DARK && shell_changed(&sh));
    press(&sh, OS_KEY_LEFT, 0);
    CHECK(sh.settings.icon_style == SHELL_ICONS_CLASSIC && shell_changed(&sh));
    CHECK_EQ(sh.settings.screen_off, 4);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.settings.always_on);
    CHECK_EQ(shell_screen_off(&sh), MINUTE);
    press(&sh, OS_KEY_UP, 0);
    for (int i = 0; i < 3; i++)
        press(&sh, OS_KEY_RIGHT, 0);
    CHECK(!sh.settings.always_on);
    press(&sh, OS_KEY_ESC, 0);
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
    /* Without radios: the switch, date and time, the zone and the 24-hour clock, even though the
     * switch is on. */
    int64_t t = 75 * MINUTE + 30 * 1000 * MS;
    press(&sh, OS_KEY_DOWN, t);
    press(&sh, OS_KEY_ENTER, t);
    CHECK(sh.edit);
    /* An unknown clock starts at noon on 1 January 2026. */
    CHECK_EQ(sh.clock[0], 12);
    CHECK_EQ(sh.clock[2], 1);
    CHECK_EQ(sh.clock[3], 1);
    CHECK_EQ(sh.clock[4], 2026);
    CHECK(!shell_typing(&sh));
    CHECK_EQ(shell_text(&sh), SHELL_TEXT_NONE);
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

    /* The switch is there without radios too, and the row stays either way. */
    press(&sh, OS_KEY_UP, t);
    for (int i = 0; i < 2; ++i) {
        bool automatic = sh.settings.automatic;
        press(&sh, OS_KEY_ENTER, t);
        CHECK_EQ(sh.settings.automatic, !automatic);
        press(&sh, OS_KEY_DOWN, t);
        press(&sh, OS_KEY_ENTER, t);
        CHECK_EQ(sh.edit, 3);
        press(&sh, OS_KEY_ESC, t);
        press(&sh, OS_KEY_UP, t);
    }
    press(&sh, OS_KEY_DOWN, t);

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
    static const char *const codes[] = {"en", "de", "es", "fr", "pl", "ru"}; /* The rows. */
    while (row(sh) < 5 && strcmp(codes[row(sh)], code))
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
    for (int i = 0; i < 4; i++)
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
    /* Two bytes a letter, and Backspace takes a whole one. */
    press(&sh, u'п', 0);
    press(&sh, u'ё', 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, u'Ж', 0);
    CHECK(!strcmp(sh.field, "пЖё"));
    press(&sh, OS_KEY_BACKSPACE, 0);
    CHECK(!strcmp(sh.field, "пё"));
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_BACKSPACE, 0);
    press(&sh, OS_KEY_BACKSPACE, 0);
    CHECK(wiped(&sh));
    CHECK(shell_key(&sh, (os_key_t){'m', OS_FN, OS_PRESS}, 0));
    key(&sh, 'm', OS_REPEAT, 0);
    CHECK_EQ(sh.settings.volume, 0);
    key(&sh, 'm', OS_RELEASE, 0);
    type(&sh, "m-+=", 0);
    CHECK(!strcmp(sh.field, "m-+="));
    for (int i = 0; i < 4; i++)
        press(&sh, OS_KEY_BACKSPACE, 0);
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
    CHECK_EQ(shell_text(&sh), SHELL_TEXT_BEGINS);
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

/* The empty list of networks says why nothing can come, and goes on looking
 * after a failure that has nothing to do with the radio. */
static void walk_dead_radio(void)
{
    static uint8_t looking[GFX_W * GFX_ROWS / 2], told[LINK_SLOW_CLOCK + 1][sizeof looking];
    shell_t sh;
    shell_settings_t s = fresh();
    radios(true);
    start_with(&sh, &s);
    language_step(&sh, "en");
    CHECK_EQ(sh.step, 1);
    int64_t later = 5000000; /* after every movement */
    draw_into(&sh, looking, later);
    link.wifi.state = LINK_FAILED;
    for (int why = 0; why <= LINK_SLOW_CLOCK; why++) {
        link.wifi.reason = (uint8_t)why;
        shell_link(&sh);
        draw_into(&sh, told[why], later);
        CHECK_EQ(!memcmp(told[why], looking, sizeof looking), why < LINK_NO_MEMORY);
    }
    CHECK(memcmp(told[LINK_NOT_STARTED], told[LINK_RADIO_BUSY], sizeof looking));
    CHECK(memcmp(told[LINK_NOT_STARTED], told[LINK_SLOW_CLOCK], sizeof looking));
    /* It runs again and finds one. */
    near(NEAR, 1);
    link.wifi.state = LINK_OFF;
    shell_link(&sh);
    draw_into(&sh, looking, later);
    CHECK(memcmp(told[LINK_SLOW_CLOCK], looking, sizeof looking));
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
    for (int reason = LINK_NO_ADDRESS; reason <= LINK_SLOW_CLOCK; reason++) {
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), LINK_JOIN);
        link.wifi.reason = (uint8_t)reason;
        shell_link(&sh);
        CHECK_EQ(sh.joining, 2 + reason);
        draw(&sh, 0);
    }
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

/* The language alone says the first zone, when the networks in reach name no country. */
static void zone_of_language(void)
{
    static const char *const known[][2] = {{"en", "GB"}, {"de", "DE"}, {"es", "ES"}, {"fr", "FR"}, {"pl", "PL"}, {"ru", "RU"}};
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        shell_t sh;
        shell_settings_t s = fresh();
        radios(true);
        near(NEAR, 3);
        start_with(&sh, &s);
        language_step(&sh, known[i][0]);
        for (int k = 0; k < 5; k++)
            press(&sh, OS_KEY_DOWN, 0);
        press(&sh, OS_KEY_ENTER, 0);
        type(&sh, "140517122026", 0);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(sh.step, 4);
        CHECK_EQ(sh.guess, city_of_country(known[i][1]));
    }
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
    CHECK_EQ(row(&sh), 4);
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
    CHECK_EQ(row(&sh), 4);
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

/* This device: erase asks first, with Keep selected, and Erase acts on a second Enter within 3 s
 * only. Any other key in between, or the 3 s, give the first press back. */
static void erases(void)
{
    enum { S = 1000000 };
    shell_t sh;
    start(&sh);
    type(&sh, "this", 0);
    press(&sh, OS_KEY_ENTER, 0);
    for (int i = 0; i < 6; i++)
        press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open && sh.dialog.twice);
    CHECK_EQ(sh.dialog.selected, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.dialog_open);
    CHECK_EQ(asked(&sh, NULL), -1);

    /* One Enter, then the 3 s run out on the screen: the label comes back by itself. */
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 10 * S);
    CHECK(sh.dialog_open && sh.again);
    draw(&sh, 10 * S);
    CHECK_EQ(shell_due(&sh), 13 * S);
    draw(&sh, 13 * S);
    CHECK(sh.dialog_open && !sh.again);
    CHECK_EQ(asked(&sh, NULL), -1);

    /* Two with 3 s between do not act, and the second waits for a third. */
    press(&sh, OS_KEY_ENTER, 20 * S);
    press(&sh, OS_KEY_ENTER, 23 * S);
    CHECK(sh.dialog_open && sh.again);
    CHECK_EQ(asked(&sh, NULL), -1);

    /* Another key between them gives the first back. A held Enter does not count. */
    press(&sh, OS_KEY_DOWN, 24 * S);
    CHECK(!sh.again);
    press(&sh, OS_KEY_ENTER, 30 * S);
    key(&sh, OS_KEY_ENTER, OS_REPEAT, 30 * S + S / 2);
    CHECK(sh.dialog_open && sh.again);
    press(&sh, OS_KEY_LEFT, 31 * S);
    press(&sh, OS_KEY_RIGHT, 31 * S);
    press(&sh, OS_KEY_ENTER, 32 * S);
    CHECK(sh.dialog_open);
    CHECK_EQ(asked(&sh, NULL), -1);

    /* Esc keeps, and the dialog opens again with nothing pressed. */
    press(&sh, OS_KEY_ESC, 33 * S);
    CHECK(!sh.dialog_open && !sh.again);
    press(&sh, OS_KEY_ENTER, 34 * S);
    press(&sh, OS_KEY_RIGHT, 34 * S);
    press(&sh, OS_KEY_ENTER, 35 * S);
    CHECK(sh.dialog_open);
    shell_go_home(&sh);
    CHECK(!sh.again);

    /* Two within 3 s erase. */
    type(&sh, "this", 40 * S);
    press(&sh, OS_KEY_ENTER, 40 * S);
    for (int i = 0; i < 6; i++)
        press(&sh, OS_KEY_DOWN, 40 * S);
    press(&sh, OS_KEY_ENTER, 40 * S);
    press(&sh, OS_KEY_RIGHT, 40 * S);
    press(&sh, OS_KEY_ENTER, 41 * S);
    CHECK_EQ(asked(&sh, NULL), -1);
    press(&sh, OS_KEY_ENTER, 44 * S - 1);
    CHECK(!sh.dialog_open);
    CHECK_EQ(asked(&sh, NULL), LINK_ERASE);
}

/* The native build cannot choose between versions, but it can erase. */
static void fixed_firmware(void)
{
    shell_t sh;
    start(&sh);
    link.fixed_firmware = true;
    type(&sh, "this", 0);
    press(&sh, OS_KEY_ENTER, 0);
    for (int i = 0; i < 4; i++) /* Right after the version. */
        press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open && sh.dialog.twice);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 1000000);
    CHECK_EQ(asked(&sh, NULL), LINK_ERASE);
    link.fixed_firmware = false;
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
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.dialog_open);
    CHECK_EQ(asked(&sh, NULL), -1);
    press(&sh, OS_KEY_ENTER, 0);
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
    for (int i = 0; i < 4; i++)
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
/* Apps of the store with names of every length, in every state. */
static link_app_t offered[LINK_APPS_MAX];

static void shake_store(void)
{
    static char wide_text[LINK_APP_SUMMARY_MAX + 1];
    memset(wide_text, 'W', LINK_APP_SUMMARY_MAX);
    link_store_t *st = &link.store;
    st->state = (uint8_t)rnd(LINK_STORE_FAILED + 1);
    st->why = (uint8_t)rnd(LINK_STORE_CARD_FOREIGN + 1);
    st->count = (uint8_t)rnd(LINK_APPS_MAX + 1);
    st->app = (uint8_t)(st->count ? rnd(st->count) : 0);
    st->need_kb = rnd(1u << 20);
    st->most_kb = rnd(1u << 20);
    st->apps = st->state >= LINK_STORE_READY ? offered : NULL;
    st->count = st->apps ? st->count : 0;
    for (int i = 0; i < st->count; i++) {
        link_app_t *a = &offered[i];
        link_name_t n = broken();
        memcpy(a->name, n.bytes, n.len < 31 ? n.len : 31);
        a->name[n.len < 31 ? n.len : 31] = 0;
        a->author = a->name;
        a->state = (uint8_t)rnd(LINK_APP_TOO_NEW + 1);
        a->card = rnd(2);
        a->card_error = a->card && !rnd(8);
        a->card_foreign = a->card && !a->card_error && !rnd(8);
        static const uint8_t icon[] = {65, 10, 10, 130, 200, 10, 100, 200, 0};
        a->size = 1 + rnd(256 * 1024);
        a->icon = rnd(2) ? icon : NULL;
        a->category = (uint8_t)rnd(LINK_CATEGORIES + 1);
        a->featured = (uint8_t)(rnd(8) ? 0 : 1 + rnd(LINK_FEATURED_MAX + 1));
        a->fresh = !rnd(8);
        strcpy(a->version, rnd(2) ? "1.10.100-beta.1" : "2");
        strcpy(a->have, "1.0.0");
        a->summary = wide_text + rnd(LINK_APP_SUMMARY_MAX + 1);
    }
    st->done = st->count ? rnd(offered[st->app].size + 1) : 0;
}

/* `available` stays, as it does in a build. */
static void shake_drive(void)
{
    link_drive_t *d = &link.drive;
    d->state = (uint8_t)rnd(LINK_DRIVE_FAILED + 1);
    d->why = (uint8_t)(d->state == LINK_DRIVE_FAILED ? LINK_DRIVE_NO_CARD + rnd(3) : rnd(3));
    d->music = rnd(2);
    d->writing = rnd(2);
    d->used = rnd(2);
    d->written = rnd(3) ? rnd(1u << 24) * 256 : rnd(3000);
}

static link_guest_t guest;
static link_guest_file_t files[32];
static void shake_guest(void)
{
    static const char *const names[] = {"a", "Zażółć gęślą jaźń i jeszcze kawałek długiej nazwy", "synth.bin"};
    guest = (link_guest_t){
        .state = (uint8_t)rnd(LINK_GUEST_FAILED + 1), .percent = (uint8_t)rnd(101), .give = (uint8_t)rnd(256),
        .lose = (uint8_t)rnd(256), .count = (uint8_t)rnd(33), .card = rnd(2), .here = rnd(2), .warned = rnd(2),
        .aside = rnd(2), .size = rnd(8192), .done = rnd(8192), .takes = rnd(8192), .most = rnd(8192), .files = files,
    };
    guest.why = (uint8_t)(guest.state == LINK_GUEST_BACK && rnd(2) ? LINK_GUEST_STOPPED : rnd(LINK_GUEST_NO_START + 1));
    strcpy(guest.name, names[rnd(3)]);
    strcpy(guest.file, names[rnd(3)]);
    for (int i = 0; i < 32; i++) {
        strcpy(files[i].name, names[rnd(3)]);
        files[i].size = rnd(1u << 24);
    }
    link.guest = rnd(4) ? &guest : NULL;
    link.guest_here = rnd(2);
}

/* The last error, of an app or of one that is gone. */
static bool failed, unknown;

static bool last_error(char id[LIVE_ID], char report[SHELL_REPORT])
{
    if (!failed)
        return false;
    snprintf(id, LIVE_ID, "%s", unknown ? "gone-app" : "Snake");
    snprintf(report, SHELL_REPORT, "0.1.0 watch\nPC 0x42001234\n\nafter 12 s");
    return true;
}

static void shake(void)
{
    shake_store();
    shake_drive();
    shake_guest();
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
    link.update.state = (uint8_t)rnd(LINK_UPDATE_RESTARTING + 1);
    link.update.why = (uint8_t)rnd(LINK_UPDATE_INVALID + 1);
    link.update.percent = (uint8_t)rnd(101);
    link.device.mhz = rnd(2) ? 240 : 0;
    link.device.screen = rnd(2);
    link.device.keyboard = rnd(2);
    link.device.motion = (uint8_t)rnd(LINK_MOTION_FAILED + 1);
    for (int i = 0; i < 3; i++)
        link.device.tilt[i] = (int16_t)((int)rnd(65536) - 32768);
    failed = rnd(2);
    unknown = rnd(2);
}

/* Random keys and facts at random times, from a first start on. After each frame the layer is
 * what a fresh drawing gives, and columns outside what has to be sent did not change. */
/* --- What runs: cards, the list that plays, the controls and the strip --- */

static uint16_t lent[2 * SHELL_PICTURE + SHELL_EDGE];

static const char *id_of(int app)
{
    static char ids[11][LIVE_ID];
    strncpy(ids[app], apps[app], LIVE_ID);
    return ids[app];
}

static os_card_t card(const char *title, int64_t start, int64_t end, const char *alert)
{
    return (os_card_t){title, "line", NULL, 0xfc40, start, end, alert};
}

static int told(shell_t *sh)
{
    shell_told_t t;
    return shell_told(sh, &t) ? (int)t : -1;
}

static void play_radio(const char *owner, os_play_state_t state)
{
    playing = (live_play_t){0};
    playing.state = (uint8_t)state;
    playing.count = 3;
    playing.live = true;
    strcpy(playing.title, "Radio");
    strcpy(playing.line, "Song");
    memcpy(playing.owner, owner, strnlen(owner, LIVE_ID));
}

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
    link.drive.available = link.guest_page = link.internet = link.accounts = link.outside = true;
    config.error = last_error;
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
        } else if (what >= 82 && what < 130 && (what < 110 || sh.screen == SHELL_HOME)) {
            /* What runs comes and goes, with an app in front or not. */
            int app = (int)rnd(11);
            switch (rnd(7)) {
            case 0:
                shell_card(&sh, id_of(app),
                           rnd(4) ? &(os_card_t){"Ż", "a", NULL, 0xfc40, now, now + rnd(5000) * MS,
                                                 rnd(2) ? "Up" : NULL}
                                  : NULL,
                           now);
                break;
            case 1:
                play_radio(id_of(app), (os_play_state_t)rnd(6));
                playing.why = (uint8_t)rnd(5);
                playing.count = (uint8_t)rnd(4);
                playing.seconds = rnd(100);
                playing.length = rnd(100);
                shell_played(&sh);
                break;
            case 2:
                shell_over(&sh, rnd(3) ? (int)app : -1);
                break;
            case 3:
                shell_button(&sh, now);
                break;
            case 4:
                shell_lend(&sh, rnd(4) ? lent : NULL, sizeof lent / sizeof *lent);
                break;
            default:
                key(&sh, rnd(2) ? '-' : '=', OS_PRESS, now);
            }
            shell_told_t t;
            while (shell_told(&sh, &t))
                CHECK(t <= SHELL_ALERT);
            CHECK(sh.thing_count <= SHELL_THINGS && sh.told_count <= SHELL_TOLD_MAX);
            CHECK(sh.front < sh.thing_count || !sh.thing_count);
            CHECK(sh.strip == SHELL_THINGS || sh.over >= 0);
        } else if (what < 82) {
            /* A restart, sometimes before the first start is done. */
            shell_settings_t again = sh.settings;
            again.done = rnd(2);
            setups += !again.done;
            config.wifi = rnd(4);
            config.bluetooth = rnd(4);
            config.store = rnd(4);
            config.portal = rnd(4);
            link.fixed_firmware = rnd(2);
            link.card_update = link.usb_portal = link.fixed_firmware && rnd(4);
            start_with(&sh, &again);
        } else {
            key(&sh, codes[rnd(sizeof codes / sizeof *codes)], (os_key_kind_t)rnd(3), now);
        }
        if (shell_open(&sh) >= 0)
            shell_refuse(&sh, &missing);
        CHECK(sh.asked_count < SHELL_ASKED_MAX);
        link_request_t r;
        while (shell_request(&sh, &r)) {
            CHECK(r.ask <= LINK_GUEST_CLOSE);
            CHECK(r.ask == LINK_JOIN || !r.password[0]);
            CHECK(r.device < LINK_DEVICES_MAX);
        }
        shell_changed(&sh);

        CHECK(sh.screen <= SHELL_STORE);
        CHECK(sh.launcher.target >= 0 && sh.launcher.target < 13);
        CHECK(sh.settings.brightness >= 1 && sh.settings.brightness <= 10);
        CHECK(sh.settings.volume <= 10 && sh.settings.screen_off <= 4 && sh.settings.face < SHELL_LOOKS);
        CHECK(city_name(NULL, sh.settings.city));
        CHECK(sh.depth <= SHELL_DEPTH);
        CHECK(sh.found_selected <= sh.found_count && sh.typed_len < sizeof sh.typed);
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
    shell_over(&sh, -1);
    playing = (live_play_t){0};
    printf("%d random frames, %d first starts\n", frames, setups);
    CHECK(frames > 3000);
    config.wifi = config.bluetooth = config.store = config.portal = true;
    config.error = NULL;
    failed = link.fixed_firmware = link.card_update = link.usb_portal = false;
    link.update = (link_update_t){0};
    link.device = (link_device_t){0};
}

static void cards(void)
{
    shell_t sh;
    start(&sh);
    shell_time(&sh, NOON_UTC, 0);
    CHECK_EQ(sh.thing_count, 0);

    /* The newest card is in front. The same app replaces its card. */
    os_card_t a = card("Timer", 0, 60 * 1000 * MS, "Time is up");
    shell_card(&sh, id_of(0), &a, 0);
    os_card_t b = card("Recording", 0, 0, NULL);
    shell_card(&sh, id_of(8), &b, 0);
    CHECK_EQ(sh.thing_count, 2);
    CHECK(!strcmp(sh.cards[sh.things[0]].title, "Recording"));
    /* A card that runs has no keys: down opens its app, Space and Enter do nothing. */
    press(&sh, ' ', 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.screen == SHELL_LAUNCHER && sh.thing_count == 2);
    shell_go_home(&sh);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK(!sh.controls);
    CHECK_EQ(shell_open(&sh), 8);
    b.title = "Recording 2";
    shell_card(&sh, id_of(8), &b, 0);
    CHECK_EQ(sh.thing_count, 2);
    CHECK(!strcmp(sh.cards[sh.things[0]].title, "Recording 2"));

    /* Long texts are cut at a whole character. */
    os_card_t c = card("ŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻ", 0, 0, NULL);
    shell_card(&sh, id_of(4), &c, 0);
    const char *t = sh.cards[sh.things[0]].title;
    CHECK(strlen(t) == SHELL_CARD_TEXT - 1 && !strncmp(t, c.title, strlen(t)));

    /* A fifth app takes the place of the oldest card. */
    shell_card(&sh, id_of(3), &b, 0);
    shell_card(&sh, id_of(2), &b, 0);
    CHECK_EQ(sh.thing_count, SHELL_CARDS);
    for (int i = 0; i < SHELL_CARDS; i++)
        CHECK(strcmp(sh.cards[i].id, id_of(0)));

    /* NULL takes a card away. */
    shell_card(&sh, id_of(2), NULL, 0);
    shell_card(&sh, id_of(9), NULL, 0);
    CHECK_EQ(sh.thing_count, SHELL_CARDS - 1);

    /* At its end a card without an alert goes, one with an alert stays done and asks for a sound,
     * once, and comes forward with its controls. */
    os_card_t gone = card("Gone", 0, 10 * 1000 * MS, NULL);
    shell_card(&sh, id_of(2), &gone, 0);
    shell_card(&sh, id_of(0), &a, 0); /* Evicts the oldest. */
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK(sh.front == 1);
    CHECK_EQ(shell_due(&sh), INT64_MIN); /* Switching. */
    draw(&sh, 2000 * MS);
    CHECK(shell_due(&sh) <= 10 * 1000 * MS);
    draw(&sh, 10 * 1000 * MS);
    CHECK_EQ(sh.thing_count, SHELL_CARDS - 1);
    CHECK_EQ(told(&sh), -1);
    draw(&sh, 60 * 1000 * MS);
    int done = sh.things[sh.front];
    CHECK(done < SHELL_CARDS && sh.cards[done].done && sh.controls);
    CHECK(!strcmp(sh.cards[done].id, id_of(0)));
    CHECK_EQ(told(&sh), SHELL_ALERT);
    CHECK_EQ(told(&sh), -1);
    draw(&sh, 61 * 1000 * MS);
    CHECK_EQ(told(&sh), -1);
    /* Enter dismisses it. */
    press(&sh, OS_KEY_ENTER, 61 * 1000 * MS);
    CHECK_EQ(sh.thing_count, SHELL_CARDS - 2);
    for (int i = 0; i < SHELL_CARDS; i++)
        CHECK(strcmp(sh.cards[i].id, id_of(0)));

    /* A card that ends while its own app is in front does not ask for a sound. */
    shell_card(&sh, id_of(0), &(os_card_t){"T", "", NULL, 0, 0, 70 * 1000 * MS, "Up"}, 62000 * MS);
    shell_over(&sh, 0);
    shell_draw(&sh, &(gfx_surface_t){0}, &(gfx_scene_t){0}, 70 * 1000 * MS);
    CHECK_EQ(told(&sh), -1);
    CHECK(sh.strip == SHELL_THINGS);
    /* Over another app it shows in the strip. */
    shell_card(&sh, id_of(0), &(os_card_t){"T", "", NULL, 0, 0, 80 * 1000 * MS, "Up"}, 71000 * MS);
    shell_over(&sh, 1);
    gfx_surface_t s;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(&sh, &s, &(gfx_scene_t){0}, 80 * 1000 * MS);
    CHECK_EQ(told(&sh), SHELL_ALERT);
    CHECK(sh.strip < SHELL_CARDS && sh.cards[sh.strip].done);
}

/* A card without a picture shows the first letter of its title in small. */
static void card_letters(void)
{
    static const struct { const char *title, *small; } pairs[] = {
        {"Radio", "r"}, {"Żubr", "ż"}, {"Катюша", "к"}, {"Ямщик", "я"}, {"Ёлка", "ё"},
    };
    static uint16_t box[SHELL_PICTURE], seen[SHELL_PICTURE];
    shell_t sh;
    start(&sh);
    shell_time(&sh, NOON_UTC, 0);
    shell_lend(&sh, lent, sizeof lent / sizeof *lent);
    for (int i = -1; i < 2 * (int)(sizeof pairs / sizeof *pairs); i++) {
        const char *title = i < 0 ? "☃" : i & 1 ? pairs[i / 2].small : pairs[i / 2].title;
        os_card_t c = card(title, 0, 0, NULL);
        shell_card(&sh, id_of(0), &c, 0);
        draw(&sh, 0);
        const uint16_t *made = lent + (sh.shown_thing[0] == sh.things[0] ? 0 : SHELL_PICTURE);
        if (i < 0)
            memcpy(box, made, sizeof box);
        else if (i & 1)
            CHECK(!memcmp(seen, made, sizeof seen));
        else
            memcpy(seen, made, sizeof seen);
        CHECK(i < 0 || memcmp(box, made, sizeof box));
    }
    shell_lend(&sh, NULL, 0);
}

/* An app's flash is about to change: its card lets go of the picture, the others keep theirs. */
static void forgets(void)
{
    static const uint16_t pixels[96 * 96];
    shell_t sh;
    start(&sh);
    shell_time(&sh, NOON_UTC, 0);
    shell_lend(&sh, lent, sizeof lent / sizeof *lent);
    shell_card(&sh, id_of(0), &(os_card_t){"T", "", pixels, 0, 0, 0, NULL}, 0);
    shell_card(&sh, id_of(3), &(os_card_t){"M", "", pixels, 0, 0, 0, NULL}, 0);
    draw(&sh, 0);
    shell_forget(&sh, id_of(0));
    CHECK_EQ(shell_due(&sh), INT64_MIN);
    for (int i = 0; i < SHELL_CARDS; i++)
        if (sh.cards[i].id[0])
            CHECK((sh.cards[i].picture == NULL) == !strcmp(sh.cards[i].id, id_of(0)));
    for (int i = 0; i < 3; i++)
        CHECK(sh.shown[i].source != pixels || sh.shown_thing[i] >= SHELL_CARDS ||
              strcmp(sh.cards[sh.shown_thing[i]].id, id_of(0)));
    draw(&sh, 0);
    shell_lend(&sh, NULL, 0);
}

/* The Store keeps its backdrops where home has those of its cards, so home makes them again. */
static void store_gives_back(void)
{
    static uint16_t pixels[96 * 96];
    for (size_t i = 0; i < sizeof pixels / sizeof *pixels; i++)
        pixels[i] = 0x2318;
    static link_app_t shop[] = {{.id = "sushi", .name = "Sushi", .summary = "", .author = "", .featured = 1}};
    shell_t sh;
    open_shop(&sh, shop, 1);
    shell_go_home(&sh);
    CHECK_EQ(sh.screen, SHELL_HOME);
    shell_time(&sh, NOON_UTC, 0);
    shell_lend(&sh, lent, sizeof lent / sizeof *lent);
    shell_card(&sh, id_of(0), &(os_card_t){"T", "", pixels, 0, 0, 0, NULL}, 0);
    gfx_surface_t s;
    gfx_scene_t scene = {0};
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(&sh, &s, &scene, 0);
    CHECK(scene.backdrop);
    gfx_backdrop_t before = *scene.backdrop;
    shell_open_store(&sh, "");
    drain(&sh);
    shell_link(&sh); /* Its list is there. */
    scene = (gfx_scene_t){0};
    shell_draw(&sh, &s, &scene, 0);
    CHECK(scene.backdrop && memcmp(&before, scene.backdrop, sizeof before));
    shell_go_home(&sh);
    CHECK_EQ(sh.screen, SHELL_HOME);
    scene = (gfx_scene_t){0};
    shell_draw(&sh, &s, &scene, 0);
    CHECK(scene.backdrop && !memcmp(&before, scene.backdrop, sizeof before));
    shell_lend(&sh, NULL, 0);
}

static void list_plays(void)
{
    shell_t sh;
    start(&sh);
    shell_time(&sh, NOON_UTC, 0);
    draw(&sh, 0);
    play_radio("Music", OS_PLAYING);
    shell_played(&sh);
    CHECK_EQ(sh.thing_count, 1);
    CHECK_EQ(shell_due(&sh), INT64_MIN);
    draw(&sh, 0);
    /* What does not show does not draw again: the seconds of a stream. */
    playing.seconds = 20;
    shell_played(&sh);
    CHECK(shell_due(&sh) > 0);
    strcpy(playing.line, "Another song");
    shell_played(&sh);
    CHECK_EQ(shell_due(&sh), INT64_MIN);
    draw(&sh, 0);
    /* Nothing moves on home: the next frame is the next minute. */
    CHECK_EQ(shell_due(&sh), MINUTE);

    /* Space pauses and resumes from home, through shell_told. */
    press(&sh, ' ', 0);
    CHECK_EQ(told(&sh), SHELL_PAUSE);
    playing.state = OS_PAUSED;
    shell_played(&sh);
    press(&sh, ' ', 0);
    CHECK_EQ(told(&sh), SHELL_RESUME);

    /* The controls: left and right step, Enter is the white button, down opens the app, Esc goes
     * back. */
    playing.state = OS_PLAYING;
    shell_played(&sh);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK(sh.controls);
    press(&sh, OS_KEY_LEFT, 0);
    CHECK_EQ(told(&sh), SHELL_PREVIOUS);
    CHECK_EQ(shell_due(&sh), INT64_MIN);
    draw(&sh, 0);
    CHECK_EQ(shell_due(&sh), 160 * MS);
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK_EQ(told(&sh), SHELL_NEXT);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(told(&sh), SHELL_PAUSE);
    CHECK_EQ(shell_open(&sh), -1);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK_EQ(shell_open(&sh), 3);
    press(&sh, OS_KEY_ESC, 0);
    CHECK(!sh.controls && sh.screen == SHELL_HOME);
    press(&sh, OS_KEY_DOWN, 0);
    shell_go_home(&sh);
    CHECK(!sh.controls);

    /* One thing: right opens the launcher, as before. */
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK(sh.screen == SHELL_LAUNCHER);
    shell_go_home(&sh);

    /* It goes when the list stops. */
    playing.state = OS_SILENT;
    shell_played(&sh);
    CHECK_EQ(sh.thing_count, 0);
    press(&sh, ' ', 0);
    CHECK_EQ(told(&sh), -1);
}

static void strip(void)
{
    shell_t sh;
    start(&sh);
    shell_time(&sh, NOON_UTC, 0);
    play_radio("Music", OS_PLAYING);
    shell_played(&sh);
    shell_card(&sh, id_of(0), &(os_card_t){"Timer", "", NULL, 0, 0, 0, NULL}, 0);
    shell_lend(&sh, lent, sizeof lent / sizeof *lent);
    CHECK_EQ(shell_wants(&sh), 2 * SHELL_PICTURE + SHELL_EDGE);

    /* Over Music, G0 shows only the timer, then hides the strip. */
    shell_over(&sh, 3);
    CHECK_EQ(shell_wants(&sh), 0);
    gfx_surface_t s;
    gfx_scene_t scene;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(&sh, &s, &scene, 0);
    CHECK(!scene.white && !scene.sheet);
    CHECK_EQ(shell_due(&sh), INT64_MAX); /* The app under it is not slowed. */
    shell_button(&sh, 0);
    CHECK(sh.strip < SHELL_CARDS);
    CHECK_EQ(shell_wants(&sh), UI_THUMB * UI_THUMB + SHELL_PICTURE);
    shell_draw(&sh, &s, &scene, 0);
    CHECK(scene.white && scene.sheet);
    CHECK_EQ(shell_due(&sh), INT64_MIN); /* It slides in. */
    shell_draw(&sh, &s, &scene, 1000 * MS);
    CHECK_EQ(shell_due(&sh), INT64_MAX);
    shell_button(&sh, 0);
    CHECK(sh.strip == SHELL_THINGS);

    /* Over Notes it shows the timer, then the radio. Keys go to the strip, not the app. */
    shell_over(&sh, 4);
    shell_button(&sh, 0);
    shell_button(&sh, 0);
    CHECK(sh.strip == SHELL_CARDS);
    CHECK(shell_key(&sh, (os_key_t){'a', 0, OS_PRESS}, 0));
    CHECK(shell_key(&sh, (os_key_t){OS_KEY_RIGHT, 0, OS_PRESS}, 0));
    CHECK_EQ(told(&sh), SHELL_NEXT);
    CHECK(shell_key(&sh, (os_key_t){' ', 0, OS_PRESS}, 0));
    CHECK_EQ(told(&sh), SHELL_PAUSE);
    CHECK(shell_key(&sh, (os_key_t){OS_KEY_DOWN, 0, OS_PRESS}, 0));
    CHECK_EQ(shell_open(&sh), 3);
    CHECK(sh.strip == SHELL_THINGS);
    shell_button(&sh, 0);
    CHECK(shell_key(&sh, (os_key_t){OS_KEY_ESC, 0, OS_PRESS}, 0));
    CHECK(sh.strip == SHELL_THINGS);
    CHECK(!shell_key(&sh, (os_key_t){OS_KEY_ESC, 0, OS_PRESS}, 0));

    /* The volume: Fn with - and = over an app, as the calculator has its own - and +. */
    uint8_t v = sh.settings.volume;
    CHECK(!shell_key(&sh, (os_key_t){'-', 0, OS_PRESS}, 0));
    CHECK(!shell_key(&sh, (os_key_t){'+', 0, OS_PRESS}, 0));
    CHECK(shell_key(&sh, (os_key_t){'-', OS_FN, OS_PRESS}, 1000 * MS));
    CHECK(sh.settings.volume == v - 1 && shell_changed(&sh));
    shell_draw(&sh, &s, &scene, 1000 * MS);
    CHECK(scene.white && scene.sheet);
    CHECK_EQ(shell_due(&sh), 2400 * MS);
    shell_draw(&sh, &s, &scene, 2400 * MS);
    CHECK(!scene.white);
    CHECK(shell_key(&sh, (os_key_t){'=', OS_FN, OS_PRESS}, 0));
    CHECK(sh.settings.volume == v);

    /* A release goes where its press went. */
    os_key_t fn_minus = {'-', OS_FN, OS_PRESS}, esc = {OS_KEY_ESC, 0, OS_PRESS};
    os_key_t a = {'a', 0, OS_PRESS};
    CHECK(shell_key(&sh, fn_minus, 0));
    fn_minus.kind = OS_REPEAT;
    CHECK(shell_key(&sh, fn_minus, 0));
    fn_minus.kind = OS_RELEASE;
    CHECK(shell_key(&sh, fn_minus, 0));
    CHECK(!shell_key(&sh, a, 0)); /* The app's, and so is its release under the strip. */
    shell_button(&sh, 0);
    a.kind = OS_RELEASE;
    CHECK(!shell_key(&sh, a, 0));
    CHECK(shell_key(&sh, esc, 0)); /* Hides the strip. */
    CHECK(sh.strip == SHELL_THINGS);
    esc.kind = OS_RELEASE;
    CHECK(shell_key(&sh, esc, 0));
    CHECK(!shell_key(&sh, esc, 0));

    /* Enter opens an app from the launcher: the app does not get its release. */
    shell_over(&sh, -1);
    shell_go_home(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    key(&sh, OS_KEY_ENTER, OS_PRESS, 0);
    CHECK(shell_open(&sh) >= 0);
    shell_over(&sh, 4);
    CHECK(shell_key(&sh, (os_key_t){OS_KEY_ENTER, 0, OS_RELEASE}, 0));
    CHECK(!shell_key(&sh, (os_key_t){OS_KEY_ENTER, 0, OS_RELEASE}, 0));
    shell_go_home(&sh);

    /* Nothing runs but the app's own: G0 shows nothing. */
    playing.state = OS_SILENT;
    shell_played(&sh);
    shell_card(&sh, id_of(0), NULL, 0);
    shell_button(&sh, 0);
    CHECK(sh.strip == SHELL_THINGS);
    shell_over(&sh, -1);

    /* On home the plain keys change the volume, up to 10 and not past it. */
    for (int i = 0; i < 12; i++)
        press(&sh, '=', 0);
    CHECK_EQ(sh.settings.volume, 10);
    press(&sh, '-', 0);
    CHECK_EQ(sh.settings.volume, 9);

    /* Without the memory nothing breaks: the pictures are left out. */
    play_radio("Music", OS_PLAYING);
    shell_played(&sh);
    shell_lend(&sh, NULL, 0);
    draw(&sh, 0);
    shell_lend(&sh, lent, sizeof lent / sizeof *lent);
    draw(&sh, 0);
    playing = (live_play_t){0};
}

/* --- Another firmware --- */

static void start_guest(shell_t *sh, link_guest_t facts)
{
    link_request_t r;
    start(sh);
    link.guest_page = true;
    link.guest = NULL;
    type(sh, "boot", 0);
    press(sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh->screen, SHELL_SETTINGS);
    CHECK_EQ(sh->edit, EDIT_GUEST);
    CHECK(asked(sh, &r) == LINK_GUEST_OPEN && r.app == LINK_GUEST_CHOICE);
    draw(sh, 0); /* Before the system has answered. */
    press(sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(sh, NULL), -1);
    guest = facts;
    guest.files = files;
    strcpy(guest.name, "Tools");
    strcpy(guest.file, "synth.bin");
    link.guest = &guest;
    shell_link(sh);
}

/* The last row, and only where another firmware can start. */
static void guest_rows(void)
{
    for (int i = 0; i < 4; i++) {
        shell_t sh;
        radios(false);
        link.drive.available = i & 1;
        link.guest_page = i & 2;
        start_with(&sh, &set_up);
        press(&sh, OS_KEY_RIGHT, 0);
        press(&sh, OS_KEY_LEFT, 0);
        press(&sh, OS_KEY_ENTER, 0);
        for (int k = 0; k < 20; k++)
            press(&sh, OS_KEY_DOWN, 0);
        int last = row(&sh);
        CHECK_EQ(last, 6 + (i & 1) + (i >> 1));
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(sh.edit, i & 2 ? EDIT_GUEST : i & 1 ? EDIT_DRIVE : 0);
        if (i & 2) {
            CHECK_EQ(asked(&sh, NULL), LINK_GUEST_OPEN);
            guest = (link_guest_t){0};
            link.guest = &guest;
            shell_link(&sh);
            press(&sh, OS_KEY_ESC, 0);
            CHECK_EQ(asked(&sh, NULL), LINK_GUEST_CLOSE);
            CHECK(!sh.edit && row(&sh) == last && sh.screen == SHELL_SETTINGS);
        }
    }
    link.guest_page = false;
    link.guest = NULL;
}

/* What Enter, Esc and G0 ask in each state, -1 for nothing. */
static const struct {
    link_guest_t facts;
    int enter, esc, home;
} guest_states[] = {
    {{.state = LINK_GUEST_LIST, .card = true, .count = 3}, LINK_GUEST_CLOSE, LINK_GUEST_CLOSE, LINK_GUEST_CLOSE},
    {{.state = LINK_GUEST_READING}, -1, LINK_GUEST_STOP, LINK_GUEST_STOP},
    {{.state = LINK_GUEST_FOUND, .warned = true}, LINK_GUEST_WRITE, LINK_GUEST_AGAIN, LINK_GUEST_CLOSE},
    {{.state = LINK_GUEST_FOUND}, -1, LINK_GUEST_AGAIN, LINK_GUEST_CLOSE},
    {{.state = LINK_GUEST_FOUND, .warned = true, .aside = true}, -1, LINK_GUEST_AGAIN, LINK_GUEST_CLOSE},
    {{.state = LINK_GUEST_COPYING}, -1, LINK_GUEST_STOP, LINK_GUEST_STOP},
    {{.state = LINK_GUEST_READY, .here = true}, LINK_GUEST_START, LINK_GUEST_AGAIN, LINK_GUEST_CLOSE},
    {{.state = LINK_GUEST_LEAVING, .here = true}, -1, LINK_GUEST_STOP, LINK_GUEST_STOP},
    {{.state = LINK_GUEST_REMOVING, .here = true}, -1, -1, -1},
    {{.state = LINK_GUEST_MOVING}, -1, LINK_GUEST_STOP, LINK_GUEST_STOP},
    {{.state = LINK_GUEST_RESTARTING}, -1, -1, -1},
    {{.state = LINK_GUEST_CUT}, LINK_GUEST_READ, LINK_GUEST_AGAIN, LINK_GUEST_CLOSE},
    {{.state = LINK_GUEST_BACK, .here = true}, LINK_GUEST_CLOSE, LINK_GUEST_CLOSE, LINK_GUEST_CLOSE},
    {{.state = LINK_GUEST_IN_WAY, .here = true}, LINK_GUEST_CLOSE, LINK_GUEST_CLOSE, LINK_GUEST_CLOSE},
    {{.state = LINK_GUEST_FAILED}, LINK_GUEST_AGAIN, LINK_GUEST_AGAIN, LINK_GUEST_CLOSE},
};

static void guest_keys(void)
{
    enum { HOME = 1 };
    static const uint16_t codes[] = {OS_KEY_ENTER, OS_KEY_ESC, HOME, OS_KEY_LEFT, OS_KEY_RIGHT, OS_KEY_UP,
                                     OS_KEY_BACKSPACE, OS_KEY_TAB, ' ', 'a', '1'};
    for (size_t i = 0; i < sizeof guest_states / sizeof *guest_states; i++) {
        for (size_t k = 0; k < sizeof codes / sizeof *codes; k++) {
            shell_t sh;
            link_request_t r;
            int code = codes[k], failures = test_failures;
            int want = code == OS_KEY_ENTER ? guest_states[i].enter
                       : code == OS_KEY_ESC ? guest_states[i].esc
                       : code == HOME       ? guest_states[i].home
                                            : -1;
            start_guest(&sh, guest_states[i].facts);
            if (code == HOME) {
                shell_go_home(&sh);
            } else {
                key(&sh, codes[k], OS_REPEAT, 0);
                key(&sh, codes[k], OS_RELEASE, 0);
                CHECK(sh.edit == EDIT_GUEST && asked(&sh, NULL) < 0);
                key(&sh, codes[k], OS_PRESS, 0);
            }
            CHECK_EQ(asked(&sh, &r), want);
            CHECK_EQ(asked(&sh, NULL), -1);
            CHECK(want != LINK_GUEST_WRITE || !r.on);
            CHECK(want != LINK_GUEST_READ || r.app == LINK_GUEST_SAME);
            CHECK_EQ(sh.edit == EDIT_GUEST, want != LINK_GUEST_CLOSE);
            CHECK_EQ(sh.screen, want == LINK_GUEST_CLOSE && code == HOME ? SHELL_HOME : SHELL_SETTINGS);
            CHECK(!sh.dialog_open);
            draw(&sh, 0);
            if (test_failures > failures) {
                printf("in state %zu with key %d\n", i, code);
                return;
            }
        }
    }
    /* In both pages with two choices the harmless one comes first. */
    for (int state = LINK_GUEST_BACK; state <= LINK_GUEST_IN_WAY; state++) {
        shell_t sh;
        start_guest(&sh, (link_guest_t){.state = (uint8_t)state, .here = true});
        press(&sh, OS_KEY_RIGHT, 0);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), LINK_GUEST_REMOVE);
    }
    /* The warning too, and only its other answer leads on. */
    for (int yes = 0; yes < 2; yes++) {
        shell_t sh;
        start_guest(&sh, (link_guest_t){.state = LINK_GUEST_FOUND});
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), -1);
        if (yes)
            press(&sh, OS_KEY_RIGHT, 0);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), yes ? LINK_GUEST_WRITE : LINK_GUEST_AGAIN);
    }
    link.guest_page = false;
    link.guest = NULL;
}

/* --- The card as a USB drive --- */

/* The screen of the drive, from the search, with the card here and nothing playing. */
static void start_drive(shell_t *sh)
{
    start(sh);
    link.drive.available = true;
    type(sh, "usb", 0);
    press(sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh->screen, SHELL_SETTINGS);
    CHECK_EQ(sh->edit, EDIT_DRIVE);
    draw(sh, 0);
}

static void drive_is(shell_t *sh, link_drive_t facts)
{
    facts.available = true;
    link.drive = facts;
    shell_link(sh);
}

static bool on_drive(const shell_t *sh)
{
    return sh->screen == SHELL_SETTINGS && sh->edit == EDIT_DRIVE;
}

/* The row is the last one, whatever else the page has, and only where there is a drive. */
static void drive_rows(void)
{
    for (int i = 0; i < 8; i++) {
        bool radio = i & 1, fixed = i & 2, drive = i & 4;
        shell_t sh;
        radios(radio);
        link.fixed_firmware = fixed;
        link.drive.available = drive;
        start_with(&sh, &set_up);
        press(&sh, OS_KEY_RIGHT, 0); /* The launcher, on its first tile. */
        press(&sh, OS_KEY_LEFT, 0); /* Settings is the last. */
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(sh.screen, SHELL_SETTINGS);
        for (int k = 0; k < 20; k++)
            press(&sh, OS_KEY_DOWN, 0);
        /* The portal hides with the radios, and with an update as before. */
        CHECK_EQ(row(&sh), 5 + 2 * radio + !fixed + (radio && !fixed) + drive);
        draw(&sh, 5000 * MS);
        int last = row(&sh);
        float top = sh.scroll.target;
        press(&sh, OS_KEY_ENTER, 5000 * MS);
        CHECK_EQ(sh.edit, drive ? EDIT_DRIVE : 0);
        if (drive) {
            draw(&sh, 5000 * MS);
            press(&sh, OS_KEY_ESC, 5000 * MS);
            CHECK(!sh.edit && sh.depth == 1 && row(&sh) == last && sh.scroll.target == top);
            CHECK(ui_spring_settled(&sh.scroll, 5000 * MS));
        }
        CHECK(!drive || asked(&sh, NULL) < 0);

        /* The search finds the row, and goes back to it. */
        shell_go_home(&sh);
        type(&sh, "usb", 0);
        CHECK_EQ(sh.found_count > 0, drive);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(on_drive(&sh), drive);
        if (drive) {
            press(&sh, OS_KEY_ESC, 0);
            CHECK(!sh.edit && row(&sh) == last && sh.scroll.target == top);
            press(&sh, OS_KEY_ESC, 0);
            CHECK_EQ(sh.screen, SHELL_LAUNCHER);
        }
    }
    config.wifi = config.bluetooth = config.store = config.portal = true;
}

/* The row after the radios asks the system for its view and stays selected. Only where the system
 * has one. */
static void internet_row(void)
{
    for (int i = 0; i < 4; i++) {
        bool radio = i & 1, there = i & 2;
        shell_t sh;
        radios(radio);
        link.internet = there;
        start_with(&sh, &set_up);
        press(&sh, OS_KEY_RIGHT, 0);
        press(&sh, OS_KEY_LEFT, 0);
        press(&sh, OS_KEY_ENTER, 0);
        for (int k = 0; k < 2 * radio; k++)
            press(&sh, OS_KEY_DOWN, 0);
        draw(&sh, 0);
        CHECK_EQ(asked(&sh, NULL), -1);
        if (there) {
            press(&sh, OS_KEY_ENTER, 0);
            CHECK_EQ(asked(&sh, NULL), LINK_INTERNET);
            CHECK(sh.screen == SHELL_SETTINGS && sh.depth == 1 && row(&sh) == 2 * radio && !sh.edit);
        }
        shell_go_home(&sh);
        type(&sh, "internet", 0);
        CHECK_EQ(sh.found_count > 0, there);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), there ? (int)LINK_INTERNET : -1);
        CHECK(!there || (sh.screen == SHELL_SETTINGS && row(&sh) == 2 * radio));
    }
    link.internet = false;
    config.wifi = config.bluetooth = config.store = config.portal = true;
}

/* The PIN's row after Display and its page. The system asks for the digits: here only the request
 * goes out, and nothing is said without the row. */
static void lock_rows(void)
{
    shell_t sh;
    link_request_t r;
    start(&sh);
    type(&sh, "screen lock", 0);
    CHECK_EQ(sh.found_count, 0);
    enum { ROW_LOCK = 5 };
    for (int pin = 0; pin < 2; pin++) {
        radios(true);
        link.lock = (link_lock_t){true, pin, LINK_LOCK_MINUTE};
        start_with(&sh, &set_up);
        type(&sh, "screen lock", 0);
        CHECK_EQ(sh.found_count, 1);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK(sh.screen == SHELL_SETTINGS && sh.depth == 2 && sh.rows[0] == ROW_LOCK);
        draw(&sh, 0);
        CHECK_EQ(asked(&sh, NULL), -1);
        if (!pin) {
            press(&sh, OS_KEY_ENTER, 0);
            CHECK_EQ(asked(&sh, NULL), LINK_PIN_SET);
            press(&sh, OS_KEY_DOWN, 0); /* The note does nothing. */
            press(&sh, OS_KEY_RIGHT, 0);
            CHECK_EQ(asked(&sh, NULL), -1);
            continue;
        }
        press(&sh, OS_KEY_RIGHT, 0);
        CHECK(asked(&sh, &r) == LINK_LOCK_WHEN && r.device == LINK_LOCK_FIVE);
        press(&sh, OS_KEY_LEFT, 0);
        CHECK(asked(&sh, &r) == LINK_LOCK_WHEN && r.device == LINK_LOCK_DARK);
        link.lock.when = LINK_LOCK_START; /* The ends stay. */
        shell_link(&sh);
        press(&sh, OS_KEY_RIGHT, 0);
        CHECK_EQ(asked(&sh, NULL), -1);
        press(&sh, OS_KEY_DOWN, 0);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), LINK_PIN_CHANGE);
        press(&sh, OS_KEY_DOWN, 0);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), LINK_PIN_OFF);
        /* It is off now: the page is the short one, at the row that sets one again. */
        link.lock = (link_lock_t){.available = true};
        shell_link(&sh);
        draw(&sh, 0);
        CHECK(row(&sh) == 0 && sh.depth == 2);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), LINK_PIN_SET);
    }
    radios(true);
}

/* The same for the accounts of the apps, one row below when both are there. */
static void accounts_row(void)
{
    for (int i = 0; i < 8; i++) {
        bool radio = i & 1, there = i & 2;
        int at = 2 * radio + !!(i & 4);
        shell_t sh;
        radios(radio);
        link.internet = i & 4;
        link.accounts = there;
        start_with(&sh, &set_up);
        press(&sh, OS_KEY_RIGHT, 0);
        press(&sh, OS_KEY_LEFT, 0);
        press(&sh, OS_KEY_ENTER, 0);
        for (int k = 0; k < at; k++)
            press(&sh, OS_KEY_DOWN, 0);
        draw(&sh, 0);
        CHECK_EQ(asked(&sh, NULL), -1);
        if (there) {
            press(&sh, OS_KEY_ENTER, 0);
            CHECK_EQ(asked(&sh, NULL), LINK_ACCOUNTS);
            CHECK(sh.screen == SHELL_SETTINGS && sh.depth == 1 && row(&sh) == at && !sh.edit);
        }
        shell_go_home(&sh);
        type(&sh, "app acc", 0);
        CHECK_EQ(sh.found_count > 0, there);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), there ? (int)LINK_ACCOUNTS : -1);
        CHECK(!there || (sh.screen == SHELL_SETTINGS && row(&sh) == at));
    }
    link.internet = link.accounts = false;
    config.wifi = config.bluetooth = config.store = config.portal = true;
}

/* The row for apps from outside is before the last of This device, asks the system for its view and
 * stays selected. Only where the system has one. */
static void outside_row(void)
{
    for (int i = 0; i < 4; i++) {
        bool there = i & 1;
        shell_t sh;
        radios(true);
        link.outside = there;
        link.device.mhz = i & 2 ? 240 : 0;
        config.error = i & 2 ? last_error : NULL;
        start_with(&sh, &set_up);
        type(&sh, "this dev", 0);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK(shell_device_shown(&sh));
        int rows = 0;
        while (press(&sh, OS_KEY_DOWN, 0), row(&sh) > rows)
            rows = row(&sh);
        while (asked(&sh, NULL) >= 0) {
        }
        if (there) {
            /* The question about everything stays the last one. */
            press(&sh, OS_KEY_UP, 0);
            press(&sh, OS_KEY_ENTER, 0);
            CHECK_EQ(asked(&sh, NULL), LINK_OUTSIDE);
            CHECK(shell_device_shown(&sh) && row(&sh) == rows - 1 && !sh.edit && !sh.dialog_open);
            press(&sh, OS_KEY_DOWN, 0);
        } else {
            press(&sh, OS_KEY_UP, 0);
            press(&sh, OS_KEY_ENTER, 0);
            CHECK(asked(&sh, NULL) != LINK_OUTSIDE);
            continue;
        }
        press(&sh, OS_KEY_ENTER, 0);
        CHECK(sh.dialog_open && sh.dialog.twice && asked(&sh, NULL) == -1);
    }
    /* The search finds it too and opens it in its place: Esc goes back to the rows around it. */
    for (int there = 0; there < 2; there++) {
        shell_t sh;
        link.outside = there;
        start_with(&sh, &set_up);
        type(&sh, "outside", 0);
        CHECK_EQ(sh.found_count && !sh.suggestion, there);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), there ? LINK_OUTSIDE : -1);
        if (!there)
            continue;
        CHECK(shell_device_shown(&sh) && sh.depth == 2 && !sh.dialog_open);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asked(&sh, NULL), LINK_OUTSIDE);
        press(&sh, OS_KEY_ESC, 0);
        CHECK(sh.depth == 1 && row(&sh) == ROW_DEVICE);
        CHECK_EQ(asked(&sh, NULL), -1);
    }
    link.outside = false;
    link.device.mhz = 0;
    config.error = NULL;
}

/* Cards of views the system no longer has do no harm: down opens nothing, and they can go. */
static void old_cards(void)
{
    static const char ids[][LIVE_ID] = {"!timer", "!stopwatch", "!view", "!pad"};
    for (int i = 0; i < 4; i++) {
        shell_t sh;
        start(&sh);
        shell_time(&sh, NOON_UTC, 0);
        os_card_t c = card("Old", 0, 60 * 1000 * MS, "Time is up");
        shell_card(&sh, ids[i], &c, 0);
        draw(&sh, 0);
        press(&sh, OS_KEY_DOWN, 0);
        CHECK_EQ(shell_open(&sh), -1);
        draw(&sh, 60 * 1000 * MS);
        shell_card(&sh, ids[i], NULL, 60 * 1000 * MS);
        CHECK_EQ(sh.thing_count, 0);
        shell_go_home(&sh);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    }
}

/* What a press does in a state. */
typedef enum { NOTHING, SAYS_MUSIC, GIVES, TAKES, ASKS, CLOSES, LEAVES } does_t;

static const struct {
    link_drive_t facts;
    does_t enter, esc;
} drive_states[] = {
    {{.state = LINK_DRIVE_OFF}, GIVES, LEAVES},
    {{.state = LINK_DRIVE_OFF, .music = true}, SAYS_MUSIC, LEAVES},
    {{.state = LINK_DRIVE_STARTING, .music = true}, NOTHING, NOTHING},
    {{.state = LINK_DRIVE_STARTING, .used = true}, NOTHING, NOTHING},
    {{.state = LINK_DRIVE_WAITING}, NOTHING, TAKES},
    {{.state = LINK_DRIVE_WAITING, .used = true}, NOTHING, ASKS},
    {{.state = LINK_DRIVE_ON}, NOTHING, TAKES},
    {{.state = LINK_DRIVE_ON, .used = true}, NOTHING, ASKS},
    {{.state = LINK_DRIVE_ON, .used = true, .writing = true, .written = 9000}, NOTHING, ASKS},
    {{.state = LINK_DRIVE_ON, .used = true, .written = 9000}, NOTHING, ASKS},
    {{.state = LINK_DRIVE_QUIET}, TAKES, TAKES},
    {{.state = LINK_DRIVE_QUIET, .used = true, .written = 9000}, ASKS, ASKS},
    {{.state = LINK_DRIVE_RETURNING}, NOTHING, NOTHING},
    {{.state = LINK_DRIVE_RETURNING, .used = true}, NOTHING, NOTHING},
    {{.state = LINK_DRIVE_BACK, .why = LINK_DRIVE_EJECTED}, CLOSES, CLOSES},
    {{.state = LINK_DRIVE_BACK, .why = LINK_DRIVE_TORN, .used = true}, CLOSES, CLOSES},
    {{.state = LINK_DRIVE_BACK, .why = LINK_DRIVE_LOST}, CLOSES, CLOSES},
    {{.state = LINK_DRIVE_FAILED, .why = LINK_DRIVE_NO_CARD}, CLOSES, CLOSES},
    {{.state = LINK_DRIVE_FAILED, .why = LINK_DRIVE_BUSY, .music = true}, CLOSES, CLOSES},
    {{.state = LINK_DRIVE_FAILED, .why = LINK_DRIVE_NO_USB}, CLOSES, CLOSES},
};

/* Every key in every state: what it asks, and where it leads. */
static void drive_keys(void)
{
    enum { HOME = 1 }; /* G0, among the codes. */
    static const uint16_t codes[] = {
        OS_KEY_ENTER, OS_KEY_ESC,       HOME,          OS_KEY_UP, OS_KEY_DOWN, OS_KEY_LEFT,
        OS_KEY_RIGHT, OS_KEY_BACKSPACE, OS_KEY_DELETE, OS_KEY_TAB, ' ',        'a',
        'u',          '-',              '=',           'm',        '1',        0x105,
    };
    for (size_t i = 0; i < sizeof drive_states / sizeof *drive_states; i++) {
        for (size_t k = 0; k < sizeof codes / sizeof *codes; k++) {
            shell_t sh;
            link_request_t r;
            int code = codes[k], failures = test_failures;
            does_t does = code == OS_KEY_ENTER                 ? drive_states[i].enter
                          : code == OS_KEY_ESC || code == HOME ? drive_states[i].esc
                                                               : NOTHING;
            start_drive(&sh);
            drive_is(&sh, drive_states[i].facts);
            if (code != HOME) {
                key(&sh, codes[k], OS_REPEAT, 0);
                key(&sh, codes[k], OS_RELEASE, 0);
                CHECK(on_drive(&sh) && !sh.dialog_open && asked(&sh, NULL) < 0);
                key(&sh, codes[k], OS_PRESS, 0);
            } else {
                shell_go_home(&sh);
            }
            int ask = asked(&sh, &r);
            CHECK_EQ(ask, does == GIVES || does == TAKES ? (int)LINK_DRIVE
                          : does == CLOSES               ? (int)LINK_DRIVE_CLOSE
                                                         : -1);
            CHECK(ask != LINK_DRIVE || r.on == (does == GIVES));
            CHECK_EQ(asked(&sh, NULL), -1);
            CHECK_EQ(sh.dialog_open, does == ASKS);
            bool left = does == CLOSES || does == LEAVES;
            CHECK_EQ(on_drive(&sh), !left);
            CHECK_EQ(sh.screen, left && code == HOME ? SHELL_HOME : SHELL_SETTINGS);
            draw(&sh, 0);

            /* Held and let go, it does no more. Nor again, until the state shows what was asked. */
            if (code != HOME) {
                key(&sh, codes[k], OS_REPEAT, 0);
                key(&sh, codes[k], OS_RELEASE, 0);
                CHECK_EQ(sh.dialog_open, does == ASKS);
                CHECK_EQ(on_drive(&sh), !left);
                CHECK_EQ(asked(&sh, NULL), -1);
            }
            if (does == GIVES || does == TAKES) {
                shell_link(&sh);
                press(&sh, OS_KEY_ENTER, 0);
                press(&sh, OS_KEY_ESC, 0);
                shell_go_home(&sh);
                CHECK(on_drive(&sh) && !sh.dialog_open);
                CHECK_EQ(asked(&sh, NULL), -1);
            }
            if (does == SAYS_MUSIC) {
                press(&sh, OS_KEY_ENTER, 0);
                CHECK(asked(&sh, &r) == LINK_DRIVE && r.on);
                CHECK(on_drive(&sh));
            }
            if (test_failures > failures) {
                printf("in state %zu with key %d\n", i, code);
                return;
            }
        }
    }
}

/* The question over a card in use: Leave first, and gone when the card is. */
static void drive_asks(void)
{
    static const link_drive_t on = {.state = LINK_DRIVE_ON, .used = true, .written = 5000};
    shell_t sh;
    link_request_t r;
    start_drive(&sh);
    drive_is(&sh, on);

    /* Enter at once, Esc and G0 keep it there. */
    for (int i = 0; i < 3; i++) {
        press(&sh, OS_KEY_ESC, 0);
        CHECK(sh.dialog_open && !sh.dialog.selected);
        draw(&sh, 0);
        if (i == 1)
            press(&sh, OS_KEY_RIGHT, 0);
        if (i == 2)
            shell_go_home(&sh);
        else
            press(&sh, i ? OS_KEY_ESC : OS_KEY_ENTER, 0);
        CHECK(!sh.dialog_open && on_drive(&sh));
        CHECK_EQ(asked(&sh, NULL), -1);
    }

    /* Take, with a press and only once. */
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    key(&sh, OS_KEY_ENTER, OS_REPEAT, 0);
    key(&sh, OS_KEY_ENTER, OS_RELEASE, 0);
    CHECK(sh.dialog_open && asked(&sh, NULL) < 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.dialog_open && on_drive(&sh));
    CHECK(asked(&sh, &r) == LINK_DRIVE && !r.on);
    press(&sh, OS_KEY_ESC, 0);
    CHECK(!sh.dialog_open && asked(&sh, NULL) < 0);
    /* The cable comes out before the request is seen to: still asked once. */
    drive_is(&sh, (link_drive_t){.state = LINK_DRIVE_QUIET, .used = true});
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.dialog_open && asked(&sh, NULL) < 0);
    drive_is(&sh, (link_drive_t){.state = LINK_DRIVE_RETURNING});
    drive_is(&sh, (link_drive_t){.state = LINK_DRIVE_BACK, .why = LINK_DRIVE_TORN});
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asked(&sh, NULL), LINK_DRIVE_CLOSE);

    /* States that come under the question. */
    static const struct {
        link_drive_t facts;
        bool stays;
    } next[] = {
        {{.state = LINK_DRIVE_ON, .used = true, .written = 9000}, true},
        {{.state = LINK_DRIVE_QUIET, .used = true}, true},
        {{.state = LINK_DRIVE_ON}, false},
        {{.state = LINK_DRIVE_RETURNING, .used = true}, false},
        {{.state = LINK_DRIVE_BACK, .why = LINK_DRIVE_EJECTED, .used = true}, false},
        {{.state = LINK_DRIVE_BACK, .why = LINK_DRIVE_LOST, .used = true}, false},
    };
    for (size_t i = 0; i < sizeof next / sizeof *next; i++) {
        start_drive(&sh);
        drive_is(&sh, on);
        press(&sh, OS_KEY_ESC, 0);
        press(&sh, OS_KEY_RIGHT, 0);
        draw(&sh, 0);
        drive_is(&sh, next[i].facts);
        CHECK_EQ(sh.dialog_open, next[i].stays);
        CHECK(shell_due(&sh) <= 0);
        CHECK(on_drive(&sh));
        CHECK_EQ(asked(&sh, NULL), -1);
        draw(&sh, 0);
        if (next[i].stays) {
            CHECK_EQ(sh.dialog.selected, 1);
            press(&sh, OS_KEY_ENTER, 0);
            CHECK(asked(&sh, &r) == LINK_DRIVE && !r.on);
        }
    }

    /* A dialog of the caller stays through all of it, and G0 only closes it. */
    start_drive(&sh);
    drive_is(&sh, on);
    shell_refuse(&sh, &missing);
    drive_is(&sh, (link_drive_t){.state = LINK_DRIVE_QUIET, .used = true});
    CHECK(sh.dialog_open);
    shell_go_home(&sh);
    CHECK(!sh.dialog_open && on_drive(&sh));
    CHECK_EQ(shell_answer(&sh), -1);
    CHECK_EQ(asked(&sh, NULL), -1);
}

/* Music that starts or stops while the screen asks about it, a queue that is full, and what else
 * comes up meanwhile. */
static void drive_meets(void)
{
    shell_t sh;
    link_request_t r;
    start_drive(&sh);
    drive_is(&sh, (link_drive_t){.music = true});
    press(&sh, OS_KEY_ENTER, 0);
    drive_is(&sh, (link_drive_t){0}); /* It stopped by itself, */
    drive_is(&sh, (link_drive_t){.music = true});
    press(&sh, OS_KEY_ENTER, 0); /* and the next song is asked about again. */
    CHECK_EQ(asked(&sh, NULL), -1);
    press(&sh, OS_KEY_ESC, 0);
    CHECK(!sh.edit);
    press(&sh, OS_KEY_ENTER, 0); /* So it is after leaving. */
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(on_drive(&sh) && asked(&sh, NULL) < 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(asked(&sh, &r) == LINK_DRIVE && r.on);

    /* A request without room is not taken for one that was made. */
    start_drive(&sh);
    sh.asked_count = SHELL_ASKED_MAX;
    press(&sh, OS_KEY_ENTER, 0);
    drain(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(asked(&sh, &r) == LINK_DRIVE && r.on);
    drive_is(&sh, (link_drive_t){.state = LINK_DRIVE_FAILED, .why = LINK_DRIVE_BUSY});
    sh.asked_count = SHELL_ASKED_MAX;
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(on_drive(&sh));
    drain(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.edit && asked(&sh, NULL) == LINK_DRIVE_CLOSE);

    /* An alarm sounds and stays on home, as from any page. An app in front keeps G0 from the card.
     */
    start_drive(&sh);
    drive_is(&sh, (link_drive_t){.state = LINK_DRIVE_ON});
    os_card_t alarm = card("Pasta", 0, 1000 * MS, "Up");
    shell_card(&sh, id_of(0), &alarm, 0);
    draw(&sh, 1000 * MS);
    CHECK_EQ(told(&sh), SHELL_ALERT);
    CHECK(on_drive(&sh) && !sh.dialog_open);
    shell_over(&sh, 4);
    shell_go_home(&sh);
    shell_over(&sh, -1);
    CHECK(on_drive(&sh) && asked(&sh, NULL) < 0);
}

/* A new frame only for something new on the screen, and an end to the motion. */
static void drive_frames(void)
{
    shell_t sh;
    int64_t now = 10000 * MS;
    start_drive(&sh);
    draw(&sh, now);
    CHECK_EQ(shell_due(&sh), INT64_MAX);
    drive_is(&sh, (link_drive_t){.state = LINK_DRIVE_ON, .used = true});
    now += 5000 * MS; /* The first frame can be late: the card starts with it. */
    int frames = 0;
    float last = 0;
    while (shell_due(&sh) <= now && frames < 200) {
        draw(&sh, now);
        float at = ui_spring_at(&sh.scroll, now);
        CHECK(frames || at == 0);
        CHECK(at >= last || at > 0.99f);
        last = at;
        now += 16 * MS;
        frames++;
    }
    CHECK(frames > 10 && frames < 60);
    CHECK_EQ(shell_due(&sh), INT64_MAX);
    CHECK_EQ(last, 1);

    static const struct {
        link_drive_t facts;
        bool draws;
    } next[] = {
        {{.state = LINK_DRIVE_ON, .used = true, .writing = true, .written = 1023}, false},
        {{.state = LINK_DRIVE_ON, .used = true, .writing = true, .written = 1024}, true},
        {{.state = LINK_DRIVE_ON, .used = true, .writing = true, .written = 2047}, false},
        {{.state = LINK_DRIVE_ON, .used = true, .writing = true, .written = 2048}, true},
        {{.state = LINK_DRIVE_ON, .used = true, .written = 2048}, true},
        {{.state = LINK_DRIVE_ON, .written = 2100, .music = true}, false},
        {{.state = LINK_DRIVE_QUIET, .written = 2100}, true},
        {{.state = LINK_DRIVE_QUIET, .written = 9000}, false},
        {{.state = LINK_DRIVE_RETURNING, .written = 9000}, true},
    };
    for (size_t i = 0; i < sizeof next / sizeof *next; i++) {
        drive_is(&sh, next[i].facts);
        CHECK_EQ(shell_due(&sh) <= now, next[i].draws);
        draw(&sh, now);
        CHECK_EQ(shell_due(&sh), INT64_MAX);
        CHECK_EQ(ui_spring_at(&sh.scroll, now), 1);
    }
    link.wifi.state = LINK_SEARCHING;
    shell_link(&sh);
    shell_status(&sh, 31, 2);
    CHECK_EQ(shell_due(&sh), INT64_MAX);
    drive_is(&sh, (link_drive_t){.state = LINK_DRIVE_BACK});
    draw(&sh, now);
    CHECK_EQ(shell_due(&sh), INT64_MIN);
    draw(&sh, now + 2000 * MS);
    CHECK_EQ(ui_spring_at(&sh.scroll, now + 2000 * MS), 0);
}

/* Random keys against a card that goes and comes as link.h allows. The model knows on its own
 * where the card is. */
static void drive_random(void)
{
    static const uint16_t codes[] = {OS_KEY_ENTER, OS_KEY_ESC,  OS_KEY_RIGHT, OS_KEY_LEFT,
                                     OS_KEY_ENTER, OS_KEY_DOWN, OS_KEY_UP,    'u',
                                     OS_KEY_ENTER, OS_KEY_ESC,  'm',          '='};
    static uint8_t clean[sizeof layer];
    shell_t sh;
    link_drive_t *d = &link.drive;
    int gives = 0, takes = 0, asked_first = 0, closes = 0, refused = 0;
    int failures = test_failures;
    int64_t now = 0;
    bool away = false, taking = false;
    start_drive(&sh);
    for (int i = 0; i < 200000 && test_failures == failures; i++) {
        now += rnd(60) * MS;
        uint32_t what = rnd(100);
        bool enter = false, question = false, chosen = false;
        uint8_t state = d->state;
        if (what < 85) {
            os_key_t k = {codes[rnd(sizeof codes / sizeof *codes)], 0, (os_key_kind_t)rnd(3)};
            enter = k.code == OS_KEY_ENTER && k.kind == OS_PRESS && on_drive(&sh);
            question = sh.dialog_open;
            chosen = question && sh.asking && sh.dialog.selected == 1;
            shell_key(&sh, k, now);
        } else if (what < 87) {
            shell_go_home(&sh);
        } else if (what < 88) {
            shell_refuse(&sh, &missing);
        } else if (what < 89) {
            os_card_t c = card("Pasta", now, now + rnd(2000) * MS, rnd(2) ? "Up" : NULL);
            shell_card(&sh, id_of((int)rnd(4)), &c, now);
        } else if (what < 91 && !away && !on_drive(&sh)) {
            shell_go_home(&sh);
            type(&sh, "usb", now);
            press(&sh, OS_KEY_ENTER, now);
        } else if (what >= 91) {
            /* The driver, or the computer. */
            switch (d->state) {
            case LINK_DRIVE_OFF:
                if (away)
                    d->state = rnd(4) ? LINK_DRIVE_STARTING : LINK_DRIVE_FAILED;
                else
                    d->music = rnd(2);
                break;
            case LINK_DRIVE_STARTING:
                d->music = false;
                d->state = rnd(4) ? LINK_DRIVE_WAITING : LINK_DRIVE_FAILED;
                break;
            case LINK_DRIVE_WAITING:
            case LINK_DRIVE_ON:
            case LINK_DRIVE_QUIET:
                if (taking || !rnd(60)) {
                    d->state = rnd(2) ? LINK_DRIVE_RETURNING : LINK_DRIVE_BACK;
                    d->used = false;
                    break;
                }
                d->state = (uint8_t)(rnd(3) ? LINK_DRIVE_ON : LINK_DRIVE_QUIET);
                d->used = rnd(3);
                d->writing = rnd(2);
                d->written += rnd(3000);
                break;
            case LINK_DRIVE_RETURNING:
                d->state = LINK_DRIVE_BACK;
                break;
            }
            if (d->state == LINK_DRIVE_BACK || d->state == LINK_DRIVE_FAILED) {
                d->why = (uint8_t)(rnd(3) + (d->state == LINK_DRIVE_FAILED ? 3 : 0));
                away = taking = false;
            }
            shell_link(&sh);
        }

        link_request_t r;
        while (shell_request(&sh, &r)) {
            if (r.ask == LINK_DRIVE && r.on) {
                CHECK(enter && !question && state == LINK_DRIVE_OFF && !away);
                if (rnd(8)) {
                    away = true;
                    gives++;
                    continue;
                }
                /* Something else has the port. The screen waits for nothing. */
                shell_refuse_drive(&sh, &missing);
                CHECK(sh.dialog_open && on_drive(&sh));
                press(&sh, OS_KEY_ENTER, now);
                CHECK(!sh.dialog_open && on_drive(&sh) && !shell_request(&sh, &r));
                press(&sh, OS_KEY_ESC, now);
                CHECK(!on_drive(&sh));
                refused++;
            } else if (r.ask == LINK_DRIVE) {
                CHECK(away && !taking);
                CHECK(state >= LINK_DRIVE_WAITING && state <= LINK_DRIVE_QUIET);
                CHECK(!d->used || (enter && chosen));
                asked_first += d->used;
                taking = true;
                takes++;
            } else if (r.ask == LINK_DRIVE_CLOSE) {
                CHECK(state >= LINK_DRIVE_BACK && !away && !on_drive(&sh));
                *d = (link_drive_t){.available = true};
                closes++;
            }
        }
        shell_told_t t;
        while (shell_told(&sh, &t)) {
        }
        shell_open(&sh);
        shell_answer(&sh);
        CHECK(!away || on_drive(&sh));
        CHECK(!sh.dialog_open || sh.asking != 4 || (away && d->used));
        if (rnd(4) || shell_due(&sh) > now)
            continue;
        shell_t copy = sh;
        draw_into(&sh, layer, now);
        memset(clean, 0, sizeof clean);
        copy.drawn_x0 = 0;
        copy.drawn_x1 = GFX_W;
        draw_into(&copy, clean, now);
        CHECK(!memcmp(layer, clean, sizeof layer));
    }
    printf("the card given %d times, taken back %d times, %d after a question, %d ends read\n",
           gives, takes, asked_first, closes);
    CHECK(gives > 500 && refused > 50 && takes > 200 && asked_first > 20 && closes > 500);
}

/* The time played beside Play on the Games screen. */
static void played_times(void)
{
    static const struct {
        uint32_t seconds;
        const char *en, *pl;
    } times[] = {
        {1, "Played 1 min", "Grane 1 min"},
        {59, "Played 1 min", "Grane 1 min"},
        {60, "Played 1 min", "Grane 1 min"},
        {45 * 60 + 59, "Played 45 min", "Grane 45 min"},
        {3600, "Played 1 h", "Grane 1 h"},
        {2 * 3600 + 10 * 60, "Played 2 h 10 min", "Grane 2 h 10 min"},
        {125 * 3600 + 3 * 60 + 1, "Played 125 h 3 min", "Grane 125 h 3 min"},
    };
    char out[48];
    CHECK(!shell_played_text("en", out, sizeof out, 0));
    for (size_t i = 0; i < sizeof times / sizeof *times; i++) {
        CHECK(!strcmp(shell_played_text("en", out, sizeof out, times[i].seconds), times[i].en));
        CHECK(!strcmp(shell_played_text("pl", out, sizeof out, times[i].seconds), times[i].pl));
    }
}

int main(void)
{
    played_times();
    launcher_wraps();
    redirects();
    volume_shortcuts();
    icon_style(SHELL_ICONS_DARK);
    icon_style(SHELL_ICONS_LIGHT);
    opens();
    store_search();
    store_wanted();
    store_shelves();
    store_full();
    store_updates();
    empty_store();
    searches();
    finds_cyrillic();
    searches_cyrillic();
    keys_page();
    typos();
    polish();
    steps();
    clock_by_hand();
    time_facts();
    quiet();
    walk_straight();
    walk_without_wifi();
    walk_dead_radio();
    walk_wrong_password();
    zone_of_language();
    walk_back();
    walk_changing_list();
    fixed_firmware();
    radio_pages();
    lock_rows();
    erases();
    depth();
    home_from_everywhere();
    cards();
    card_letters();
    forgets();
    store_gives_back();
    list_plays();
    strip();
    guest_rows();
    guest_keys();
    drive_rows();
    internet_row();
    accounts_row();
    outside_row();
    old_cards();
    drive_keys();
    drive_asks();
    drive_meets();
    drive_frames();
    drive_random();
    random_keys();
    TEST_END();
}
