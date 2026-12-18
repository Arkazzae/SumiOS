/* Moments of the system screens as the shell draws them, against the approved pictures. The first
 * start and settings use the facts of the design pictures, in English and in Polish. */
#include <string.h>

#include "screen.h"
#include "shell/cities.h"
#include "shell/shell.h"
#include "text.h"
#include "ui/picture.h"

#define MS     1000LL
#define MINUTE (60 * 1000 * MS)
/* 17 December 2026, 13:05 UTC. */
#define NOW_UTC ((int64_t)(city_days(2026, 12, 17) * 1440 + 13 * 60 + 5) * MINUTE)

static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static const char *language = "en";
/* The time of the walks. Keys come at it, and every moment lets 2 s pass first, so that what moves
 * has come to rest. */
static int64_t walk;

/* Draws the shell for `at` over whatever it drew before, as the device does. */
static void show(const char *name, shell_t *sh, int64_t at)
{
    gfx_surface_t s;
    gfx_scene_t scene;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(sh, &s, &scene, at);
    approve(name, &scene);
}

/* The same, named for the language, as "first-hello-pl". */
static void moment(const char *name, shell_t *sh)
{
    char full[48];
    snprintf(full, sizeof full, "%s-%s", name, language);
    walk += 2000 * MS;
    show(full, sh, walk);
}

typedef struct {
    const char *english, *polish;
    const gfx_icon_t *icon;
    uint8_t group;
} app_t;

/* By name: Clock, Files, Music, Notes, Snake, Weather, Żółty kot. */
static const app_t apps[] = {
    {"Clock", "Clock", &gfx_icon_clock, 0},         {"Weather", "Weather", &gfx_icon_weather, 0},
    {"Files", "Files", &gfx_icon_files, 0},         {"Music", "Music", &gfx_icon_music, 0},
    {"Notes", "Notes", &gfx_icon_notes, 0},         {"Snake", "Snake", &gfx_icon_snake, 0},
    {"Żółty kot", "Żółty kot", &gfx_icon_store, 0},
};

/* The row of the design pictures. Icons of the set stand in for those not drawn yet. */
static const app_t games[] = {
    {"Clock", "Zegar", &gfx_icon_clock, 0},
    {"Calendar", "Kalendarz", &gfx_icon_timer, 0},
    {"Music", "Muzyka", &gfx_icon_music, 0},
    {"Fishing", "Wędkowanie", &gfx_icon_radio, SHELL_GAMES},
    {"Snake", "Snake", &gfx_icon_snake, SHELL_GAMES},
    {"Reader", "Czytnik", &gfx_icon_text, 0},
    {"Paint", "Rysowanie", &gfx_icon_moon, 0},
    {"Notes", "Notatki", &gfx_icon_notes, 0},
};

static const app_t *list = apps;

static void app(int i, const char *l, shell_app_t *out)
{
    const app_t *a = &list[i];
    *out = (shell_app_t){strcmp(l, "pl") ? a->english : a->polish, a->english, a->icon->data,
                         a->group, NULL};
}

static link_t link;
static live_play_t playing;
static shell_config_t config = {app, 7, "0.1.0", &link, true, &playing};
static uint8_t face; /* The look of home for start. */

static void press(shell_t *sh, uint16_t code, int64_t now)
{
    shell_key(sh, (os_key_t){code, 0, OS_PRESS}, walk + now);
}

static void type(shell_t *sh, const char *text)
{
    while (*text)
        press(sh, (uint16_t)*text++, 0);
}

static void times(shell_t *sh, uint16_t code, int n)
{
    while (n--)
        press(sh, code, 0);
}

static link_name_t name(const char *s)
{
    link_name_t n = {(uint8_t)strlen(s), {0}};
    memcpy(n.bytes, s, n.len);
    return n;
}

static const char *say(const char *en, const char *pl)
{
    return strcmp(language, "pl") ? en : pl;
}

static void start(shell_t *sh, bool done)
{
    link = (link_t){.flash_free = 2200, .card_free = 12 * 1024 * 1024};
    link.wifi.on = link.bluetooth.on = true;
    link.wifi.connected = link.bluetooth.connected = -1;
    shell_settings_t s = {"en", 7, 5, 1, 0, true, true, done, true, true, face};
    memcpy(s.language, language, 3);
    s.city = (uint8_t)city_of_country(strcmp(language, "pl") ? "GB" : "PL");
    shell_start(sh, &config, &s);
    shell_status(sh, 78, 0);
}

static void first_start(void)
{
    shell_t sh;
    start(&sh, false);
    moment("first-hello", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    link.wifi.near_count = 3;
    link.wifi.near[0] = (link_network_t){name(say("Home", "Dom")), 3, true};
    link.wifi.near[1] = (link_network_t){name(say("Neighbours", "Sąsiedzi")), 2, true};
    link.wifi.near[2] = (link_network_t){name(say("Café", "Kawiarnia")), 1, false};
    shell_link(&sh);
    moment("first-wifi", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    type(&sh, say("colourful fish", "kolorowe ryby"));
    moment("first-password", &sh);
    times(&sh, OS_KEY_BACKSPACE, 14);
    type(&sh, say("colorful fish", "kolorowe rybki"));
    press(&sh, OS_KEY_ENTER, 0);
    link.wifi.state = LINK_FAILED;
    link.wifi.reason = LINK_WRONG_PASSWORD;
    shell_link(&sh);
    moment("first-wrong", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    link.wifi.state = LINK_ONLINE;
    link.wifi.known_count = 1;
    link.wifi.known[0] = link.wifi.near[0].name;
    link.wifi.connected = 0;
    shell_link(&sh);
    shell_status(&sh, 78, 3);
    shell_time(&sh, NOW_UTC, walk);
    moment("first-zone", &sh);
    type(&sh, say("new", "now"));
    moment("first-zone-typed", &sh);

    /* Without Wi-Fi: the date and time, then the keys. */
    start(&sh, false);
    press(&sh, OS_KEY_ENTER, 0);
    shell_link(&sh);
    times(&sh, OS_KEY_DOWN, 3);
    press(&sh, OS_KEY_ENTER, 0);
    type(&sh, "140517122026");
    times(&sh, OS_KEY_LEFT, 4);
    moment("first-time", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    shell_status(&sh, 78, 3);
    moment("first-keys", &sh);
}

static void settings(void)
{
    shell_t sh;
    start(&sh, true);
    shell_status(&sh, 78, 3);
    shell_time(&sh, NOW_UTC, walk);
    link.wifi.state = LINK_ONLINE;
    link.wifi.known_count = 2;
    link.wifi.known[0] = name(say("Office", "Biuro"));
    link.wifi.known[1] = name(say("Home", "Dom"));
    link.wifi.connected = 1;
    link.bluetooth.count = 2;
    link.bluetooth.devices[0] = name("Laptop");
    link.bluetooth.devices[1] = name(say("Phone", "Telefon"));
    link.bluetooth.connected = 0;
    /* Synced at 9:12 in London, or in Warsaw. */
    link.synced = (NOW_UTC / MINUTE - 233 - (strcmp(language, "pl") ? 0 : 60)) * 60;

    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    moment("settings", &sh);
    times(&sh, OS_KEY_DOWN, 8);
    moment("settings-scrolled", &sh);
    times(&sh, OS_KEY_UP, 8);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_DOWN, 0);
    moment("settings-wifi", &sh);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_DOWN, 0);
    shell_status(&sh, 78, 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_DOWN, 0);
    moment("settings-bluetooth", &sh);
    times(&sh, OS_KEY_DOWN, 2);
    press(&sh, OS_KEY_ENTER, 0);
    link.bluetooth.pairing = true;
    link.bluetooth.code = -1;
    shell_link(&sh);
    moment("settings-pairing-waits", &sh);
    link.bluetooth.code = 482913;
    shell_link(&sh);
    moment("settings-pairing", &sh);
    link.bluetooth.pairing = false;
    link.bluetooth.failed = true;
    link.bluetooth.reason = LINK_FULL;
    shell_link(&sh);
    moment("settings-pairing-full", &sh);
    press(&sh, OS_KEY_ESC, 0);
    link.bluetooth.failed = false;
    press(&sh, OS_KEY_ESC, 0);
    shell_status(&sh, 78, 3);
    times(&sh, OS_KEY_DOWN, 4);
    press(&sh, OS_KEY_ENTER, 0);
    moment("settings-time", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_DOWN, 0);
    moment("settings-time-manual", &sh);
    press(&sh, OS_KEY_ESC, 0);
    times(&sh, OS_KEY_DOWN, 2);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_DOWN, 5);
    moment("settings-device", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    moment("settings-erase", &sh);
}

/* Names from the air as they come: cut with an ellipsis, a zero shown as a box, broken UTF-8. */
static void strangers(void)
{
    shell_t sh;
    language = "en";
    start(&sh, true);
    link.wifi.state = LINK_ONLINE;
    link.wifi.known_count = 3;
    link.wifi.known[0] = name("ŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻŻ");
    link.wifi.known[1] = (link_name_t){3, "a\0b"};
    link.wifi.known[2] = (link_name_t){4, "\xff\xfe\xc5x"};
    link.wifi.connected = 0;
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    walk += 2000 * MS;
    show("settings-wifi-strangers", &sh, walk);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    walk += 2000 * MS;
    show("settings-wifi-stranger-dialog", &sh, walk);
}

/* The Games tile in the row, and each of its two games. */
static void group(void)
{
    shell_t sh;
    list = games;
    config.count = 8;
    start(&sh, true);
    shell_status(&sh, 80, 3);
    /* 14:05 on the clock in London too, as in the pictures. */
    shell_time(&sh, NOW_UTC + (strcmp(language, "pl") ? 60 * MINUTE : 0), walk);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_RIGHT, strcmp(language, "pl") ? 2 : 1);
    moment("shell-games", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    moment("shell-games-in", &sh);
    press(&sh, OS_KEY_RIGHT, 0);
    moment("shell-games-in2", &sh);
    list = apps;
    config.count = 7;
}

/* Every state of the update page, and the dialogs after the restart that follows. */
static void update_page(void)
{
    shell_t sh;
    const char *l = language;
    link_update_t *u = &link.update;
    start(&sh, true);
    shell_status(&sh, 78, 3);
    config.version = "0.1.0-alpha.2";
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_DOWN, 8);
    press(&sh, OS_KEY_ENTER, 0);
    link_request_t r;
    CHECK(shell_request(&sh, &r) && r.ask == LINK_UPDATE_LOOK);
    u->state = LINK_UPDATE_LOOKING;
    shell_link(&sh);
    moment("update-looking", &sh);
    u->state = LINK_UPDATE_NEWEST;
    shell_link(&sh);
    moment("update-newest", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_UPDATE_LOOK);

    *u = (link_update_t){.state = LINK_UPDATE_FOUND, .version = "0.1.0-alpha.3", .notes = 3};
    strcpy(u->note[0], say("Updates from the card", "Aktualizacje z karty"));
    strcpy(u->note[1], say("Radio controlled from home", "Radio sterowane z ekranu"));
    strcpy(u->note[2], "Calendar");
    shell_link(&sh);
    moment("update-found", &sh);
    press(&sh, OS_KEY_ESC, 0);
    moment("update-row", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!shell_request(&sh, &r));
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_UPDATE_INSTALL);

    u->state = LINK_UPDATE_INSTALLING;
    u->percent = 64;
    shell_link(&sh);
    moment("update-installing", &sh);
    press(&sh, OS_KEY_ESC, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_UPDATE_STOP);
    u->state = LINK_UPDATE_FAILED;
    u->why = LINK_UPDATE_STOPPED;
    shell_link(&sh);
    moment("update-stopped", &sh);
    u->state = LINK_UPDATE_RESTARTING;
    shell_link(&sh);
    moment("update-restarting", &sh);
    u->state = LINK_UPDATE_FAILED;
    u->why = LINK_UPDATE_NO_KEYS;
    shell_link(&sh);
    moment("update-no-keys", &sh);
    u->why = LINK_UPDATE_UNTRUSTED;
    shell_link(&sh);
    moment("update-untrusted", &sh);
    /* A list online past its time never says that this is the newest version. */
    u->why = LINK_UPDATE_STALE;
    shell_link(&sh);
    moment("update-stale", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_UPDATE_LOOK);

    /* From the card, and one that failed says so. */
    *u = (link_update_t){.state = LINK_UPDATE_FOUND, .version = "1.4.3", .card = true};
    shell_link(&sh);
    moment("update-card", &sh);
    u->card = false;
    u->failed = true;
    shell_link(&sh);
    moment("update-failed-before", &sh);

    /* Going home stops what is being written. */
    u->state = LINK_UPDATE_INSTALLING;
    shell_link(&sh);
    shell_go_home(&sh);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_UPDATE_STOP);

    /* The dialogs of the next start, as screen.c makes them. */
    char title[64], body[160];
    shell_refuse(&sh, &(ui_dialog_t){text_back_on(l, title, sizeof title, "0.1.0-alpha.2"),
                                     text_did_not_start(l, body, sizeof body, "0.1.0-alpha.3"),
                                     {text_in(l, TEXT_OK), NULL},
                                     0});
    moment("update-did-not-start", &sh);
    shell_answer(&sh);
    shell_refuse(&sh, &(ui_dialog_t){text_back_on(l, title, sizeof title, "0.1.0-alpha.2"),
                                     text_lost_power(l, body, sizeof body, "0.1.0-alpha.3"),
                                     {text_in(l, TEXT_OK), NULL},
                                     0});
    moment("update-lost-power", &sh);
    shell_refuse(&sh, &(ui_dialog_t){text_system_version(l, title, sizeof title, "0.1.0-alpha.3"),
                                     say("Updates from the card and online. Radio controlled "
                                         "from home.",
                                         "Aktualizacje z karty i z sieci. Radio sterowane z "
                                         "ekranu głównego."),
                                     {text_in(l, TEXT_OK), NULL},
                                     0});
    moment("update-done", &sh);
    *u = (link_update_t){0};
    config.version = "0.1.0";
}

/* Waves for a station, in 16 colours as os_play takes them: cream, yellow and coral on teal. */
static os_picture_t waves;

/* The web portal: its page, the address and the code, and a portal that turned itself off. */
static void portal(void)
{
    shell_t sh;
    link_portal_t *p = &link.portal;
    start(&sh, true);
    shell_status(&sh, 78, 3);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_DOWN, 9);
    press(&sh, OS_KEY_ENTER, 0);
    moment("portal-off", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    link_request_t r;
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL && r.on);
    p->state = LINK_PORTAL_STARTING;
    shell_link(&sh);
    moment("portal-starting", &sh);
    *p = (link_portal_t){LINK_PORTAL_ON, 0, 192u << 24 | 168u << 16 | 1u << 8 | 23, "482913", ""};
    shell_link(&sh);
    moment("portal-code", &sh);
    strcpy(p->host, "sumi.local");
    shell_link(&sh);
    moment("portal-code-named", &sh);
    press(&sh, OS_KEY_ESC, 0);
    moment("portal-on", &sh);
    *p = (link_portal_t){.state = LINK_PORTAL_FAILED, .why = LINK_PORTAL_NO_WIFI};
    shell_link(&sh);
    moment("portal-failed", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL && r.on);
    *p = (link_portal_t){0};
}

static void draw_waves(void)
{
    static const uint16_t colours[4] = {0x1b0f, 0xf7bb, 0xfe69, 0xf32b};
    memcpy(waves.colours, colours, sizeof colours);
    memset(waves.pixels, 0, sizeof waves.pixels);
    for (int y = 0; y < 96; y++) {
        for (int x = 0; x < 96; x++) {
            /* A wave of period 48 px and 5 px high, one every 14 px. Fixed point in 1/16 px. */
            static const int8_t sine[16] = {0, 2, 4, 5, 5, 5, 4, 2, 0, -2, -4, -5, -5, -5, -4, -2};
            int band = y - sine[x / 3 % 16] - 6, k = band / 14, at = band - k * 14;
            int c = band < 0 || at > 4 ? 0 : k % 3 == 1 ? 2 : k % 3 == 2 ? 3 : 1;
            waves.pixels[(y * 96 + x) / 2] |= (uint8_t)(c << (x & 1) * 4);
        }
    }
}

static uint16_t lent[2 * SHELL_PICTURE + SHELL_EDGE];

/* Home with what runs, as in the design pictures: the radio, a timer, the strip and the volume. */
static void live(void)
{
    shell_t sh;
    int64_t local = strcmp(language, "pl") ? 60 * MINUTE : 0; /* 14:05 in London too. */
    for (face = 0; face < 7; face++) {
        start(&sh, true);
        shell_status(&sh, 78, 3);
        shell_time(&sh, NOW_UTC + local, walk);
        char name[16];
        snprintf(name, sizeof name, "live-face-%d", face);
        moment(name, &sh);
    }
    /* Choosing the look in settings shows it. */
    face = 0;
    start(&sh, true);
    shell_status(&sh, 78, 3);
    shell_time(&sh, NOW_UTC + local, walk);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_DOWN, 5);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_DOWN, 4);
    moment("live-face-row", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    moment("live-face-choose", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.settings.face == 1 && shell_changed(&sh));

    start(&sh, true);
    shell_status(&sh, 78, 3);
    shell_time(&sh, NOW_UTC + local, walk);
    shell_lend(&sh, lent, sizeof lent / sizeof *lent);
    CHECK(shell_wants(&sh) == 0);

    draw_waves();
    playing = (live_play_t){OS_PLAYING, 0, 0, 5, true, 0x1b0f, 0, 0, &waves, "", "", "", "radio"};
    strcpy(playing.title, "Radio Fala");
    strcpy(playing.line, say("Bay", "Zatoka"));
    shell_played(&sh);
    CHECK(shell_wants(&sh) == 2 * SHELL_PICTURE + SHELL_EDGE);
    moment("live-radio", &sh);
    playing.state = OS_PAUSED;
    shell_played(&sh);
    moment("live-paused", &sh);
    playing.state = OS_WAITING;
    playing.why = OS_PLAY_NO_NETWORK;
    shell_played(&sh);
    shell_status(&sh, 78, 0);
    moment("live-lost", &sh);
    playing.state = OS_PLAYING;
    shell_played(&sh);
    shell_status(&sh, 78, 3);
    press(&sh, OS_KEY_DOWN, 0);
    moment("live-controls", &sh);
    press(&sh, OS_KEY_ESC, 0);

    /* A timer of 10 min with 4:32 left, from the clock. */
    int64_t now = walk + 2000 * MS;
    os_card_t timer = {say("Pasta", "Makaron"),
                       say("Until 14:09", "Do 14:09"),
                       NULL,
                       0xfc40,
                       now + 272 * 1000 * MS - 600 * 1000 * MS,
                       now + 272 * 1000 * MS,
                       say("Time is up", "Czas minął")};
    static const char clock[LIVE_ID] = "clock";
    shell_card(&sh, clock, &timer, now);
    walk = now - 2000 * MS;
    moment("live-timer", &sh);
    press(&sh, OS_KEY_RIGHT, 0);
    moment("live-two", &sh);
    press(&sh, OS_KEY_LEFT, 0);

    /* The timer ends: its card comes forward with its controls. */
    walk = now + 272 * 1000 * MS;
    moment("live-done", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    moment("live-dismissed", &sh);

    /* The strip over an app, then the volume over home. */
    shell_over(&sh, 4);
    CHECK(shell_wants(&sh) == 0);
    shell_button(&sh, walk);
    CHECK(shell_wants(&sh) == UI_THUMB * UI_THUMB + SHELL_PICTURE);
    moment("live-strip", &sh);
    shell_button(&sh, walk);
    shell_over(&sh, -1);
    shell_redraw(&sh);
    press(&sh, '-', 1500 * MS);
    moment("live-volume", &sh);
    playing = (live_play_t){0};
    shell_lend(&sh, NULL, 0);
}

static void start_home(shell_t *sh)
{
    language = "en";
    start(sh, true);
    shell_status(sh, 64, 0);
}

int main(void)
{
    shell_t sh;
    start_home(&sh);
    show("shell-home-unset", &sh, 7 * 60 * 1000 * MS);

    /* The launcher a moment after a step, and while a held key repeats. */
    shell_time(&sh, NOW_UTC + 60 * MINUTE, 0);
    press(&sh, OS_KEY_ENTER, 0);
    show("shell-launcher", &sh, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    show("shell-launcher-step", &sh, 90 * MS);
    shell_key(&sh, (os_key_t){OS_KEY_RIGHT, 0, OS_REPEAT}, 350 * MS);
    shell_key(&sh, (os_key_t){OS_KEY_RIGHT, 0, OS_REPEAT}, 440 * MS);
    shell_key(&sh, (os_key_t){OS_KEY_RIGHT, 0, OS_REPEAT}, 530 * MS);
    show("shell-launcher-held", &sh, 560 * MS);

    press(&sh, OS_KEY_ENTER, 2000 * MS);
    static const ui_dialog_t missing = {
        "Snake is not here yet", "It comes with a later version of SumiOS.", {"OK", NULL}, 0};
    CHECK_EQ(shell_open(&sh), 5);
    shell_refuse(&sh, &missing);
    show("shell-refused", &sh, 2000 * MS);
    press(&sh, OS_KEY_ESC, 2000 * MS);

    type(&sh, "zol");
    show("shell-search", &sh, 2000 * MS);
    press(&sh, OS_KEY_ESC, 2000 * MS);
    type(&sh, "mussic");
    show("shell-search-typo", &sh, 2000 * MS);

    /* A low battery wins over the time that is not set. */
    start_home(&sh);
    shell_status(&sh, 9, 0);
    show("shell-home-low", &sh, 0);

    /* In Polish, where a setting is found by its English name as well. */
    language = "pl";
    start(&sh, true);
    shell_status(&sh, 64, 0);
    type(&sh, "brigtness");
    show("shell-search-pl", &sh, 0);

    for (int i = 0; i < 2; i++) {
        language = i ? "pl" : "en";
        first_start();
        settings();
        update_page();
        portal();
        group();
        live();
    }
    strangers();
    TEST_END();
}
