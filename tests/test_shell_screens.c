/* Moments of the system screens as the shell draws them, against the approved pictures. The first
 * start and settings use the facts of the design pictures, in English and in Polish. */
#include <math.h>
#include <string.h>

#include "data/app_icons.h"
#include "screen.h"
#include "shell/cities.h"
#include "shell/shell.h"
#include "text.h"
#include "ui/picture.h"
#include "ui/store.h"
#include "data/store_catalogue.h"
#include "store_covers.h"

#define MS     1000LL
#define MINUTE (60 * 1000 * MS)
/* 17 December 2026, 13:05 UTC. */
#define NOW_UTC ((int64_t)(city_days(2026, 12, 17) * 1440 + 13 * 60 + 5) * MINUTE)

static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
enum { LOCALES = 6 };
static const char *const locales[LOCALES] = {"en", "pl", "ru", "es", "fr", "de"};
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
/* The screens a screenshot is not taken of. */
static bool secret(const char *name)
{
    static const char *const starts[] = {"first-password", "first-wrong", "wifi-first-joining", "wifi-wrong-password",
                                         "settings-pairing", "portal-code",
                                         "portal-starting", "portal-usb-code", "portal-usb-starting",
                                         "portal-usb-failed"};
    for (size_t i = 0; i < sizeof starts / sizeof *starts; i++)
        if (!strncmp(name, starts[i], strlen(starts[i])))
            return true;
    return !strcmp(name, "device-portal-code");
}

static void moment(const char *name, shell_t *sh)
{
    char full[48];
    if (shell_secret(sh) != secret(name)) {
        printf("%s: %s\n", name, secret(name) ? "is not kept secret" : "is kept secret");
        test_failures++;
    }
    snprintf(full, sizeof full, "%s-%s", name, language);
    walk += 2000 * MS;
    show(full, sh, walk);
}

/* Render the shell now and return the pixels row by row, as the panel would get them. */
static void pixels(shell_t *sh, int64_t at, uint16_t out[GFX_H][GFX_W])
{
    static _Alignas(16) uint16_t columns[GFX_W * GFX_ROWS];
    gfx_surface_t s;
    gfx_scene_t scene;
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(sh, &s, &scene, at);
    for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS)
        gfx_stream(&scene, x, GFX_STREAM_COLUMNS, columns + x * GFX_ROWS);
    for (int y = 0; y < GFX_H; y++)
        for (int x = 0; x < GFX_W; x++)
            out[y][x] = columns[x * GFX_ROWS + y];
}

/* A row in x[x0,x1) carries text if any pixel is bright against the dark band. */
static bool text_row(const uint16_t px[GFX_H][GFX_W], int y, int x0, int x1)
{
    for (int x = x0; x < x1 && x < GFX_W; x++) {
        uint16_t p = px[y][x];
        int r = (p >> 11) & 31, g = (p >> 5) & 63, b = p & 31;
        if (r * 8 > 150 || g * 4 > 150 || b * 8 > 150)
            return true;
    }
    return false;
}

/* On the shelf, at least one clear row is between the title, its tail included, and the caption. */
static void check_spacing(shell_t *sh)
{
    static uint16_t px[GFX_H][GFX_W];
    pixels(sh, walk + 3000 * MS, px); /* After any move has come to rest. */
    int title_last = -1, caption_top = -1, y = 30;
    while (y < 64 && text_row(px, y, 11, 160))
        title_last = y++;
    while (y < 64 && !text_row(px, y, 11, 160))
        y++;
    if (y < 64)
        caption_top = y;
    CHECK(title_last >= 0);
    CHECK(caption_top < 0 || caption_top - title_last >= 2);
}

/* The luminance of a pixel of the panel, 0 to 1. */
static double luminance(uint16_t p)
{
    double c[3] = {(p >> 11) / 31.0, (p >> 5 & 63) / 63.0, (p & 31) / 31.0}, out = 0;
    static const double weights[3] = {.2126, .7152, .0722};
    for (int i = 0; i < 3; i++)
        out += weights[i] * (c[i] <= .04045 ? c[i] / 12.92 : pow((c[i] + .055) / 1.055, 2.4));
    return out;
}

/* White letters stand at 7:1 or more on whatever the shelf has under them: a cover or a backdrop.
 * One pixel in fifty of a cover may be lighter, as a picture has its details. */
static void check_contrast(shell_t *sh, const char *what)
{
    static uint16_t with[GFX_H][GFX_W];
    static _Alignas(16) uint16_t columns[GFX_W * GFX_ROWS];
    gfx_surface_t s;
    gfx_scene_t scene;
    pixels(sh, walk + 3000 * MS, with);
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(sh, &s, &scene, walk + 3000 * MS);
    scene.white = NULL;
    for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS)
        gfx_stream(&scene, x, GFX_STREAM_COLUMNS, columns + x * GFX_ROWS);
    int all = 0, light = 0;
    for (int y = 22; y < 80; y++) {
        int end = 0; /* Where the letters of this row end. */
        for (int x = 11; x < 168; x++)
            if (luminance(with[y][x]) > .7)
                end = x;
        for (int x = 11; x <= end; x++, all++)
            light += 1.05 / (luminance(columns[x * GFX_ROWS + y]) + .05) < 6.9;
    }
    if (light * 50 > all) {
        printf("%s: %d of %d pixels under the words are too light\n", what, light, all);
        test_failures++;
    }
}

/* How lit each tile of the row is, 0 to 255, from the edge of its ground, where no artwork reaches. */
static void lit_levels(shell_t *sh, int64_t at, int level[UI_STORE_PLACES])
{
    static uint16_t px[GFX_H][GFX_W];
    pixels(sh, at, px);
    for (int k = 0; k < UI_STORE_PLACES; k++) {
        int x = 26 + UI_STORE_TILE_STEP * k - 15;
        level[k] = x < GFX_W ? (px[103][x] >> 11 & 31) * 8 : 0;
    }
}

/* The light glides from tile to tile: in every frame it is there and between the two, and at rest
 * it is on the chosen one alone. */
static void check_glide(shell_t *sh, int from, int to)
{
    static const int64_t when[] = {0, 20 * MS, 60 * MS, 150 * MS, 400 * MS};
    int level[UI_STORE_PLACES];
    for (size_t i = 0; i < sizeof when / sizeof *when; i++) {
        lit_levels(sh, walk + when[i], level);
        CHECK(level[from] + level[to] > 180);
        for (int k = 0; k < UI_STORE_PLACES; k++)
            CHECK(k == from || k == to || level[k] < 40);
    }
    lit_levels(sh, walk + 3000 * MS, level);
    for (int k = 0; k < UI_STORE_PLACES; k++)
        CHECK(k == to ? level[k] > 230 : level[k] < 40);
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
static const ui_store_cover_t *store_cover(const char *id)
{
    for (size_t i = 0; i < sizeof store_covers / sizeof *store_covers; i++)
        if (!strcmp(id, store_cover_ids[i]))
            return &store_covers[i];
    return NULL;
}

static shell_config_t config = {app,   7,        true, true, true, true, "0.1.0",
                                &link, &playing, NULL, NULL, NULL, NULL, store_cover};
static uint8_t face; /* The look of home for start. */

static void press(shell_t *sh, uint16_t code, int64_t now)
{
    shell_key(sh, (os_key_t){code, 0, OS_PRESS}, walk + now);
}

static void repeat(shell_t *sh, uint16_t code, int64_t now)
{
    shell_key(sh, (os_key_t){code, 0, OS_REPEAT}, walk + now);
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
    shell_settings_t s = {
        "en", 7, 5, 1, 0, true, true, done, true, true, face, false, SHELL_ICONS_CLASSIC};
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
    times(&sh, OS_KEY_UP, 4);
    moment("settings-display-row", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    moment("settings-display", &sh);
    times(&sh, OS_KEY_DOWN, 3);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.settings.always_on);
    moment("settings-always-on", &sh);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK_EQ(sh.settings.icon_style, SHELL_ICONS_CLASSIC);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.settings.icon_style, SHELL_ICONS_DARK);
    moment("settings-color-icons", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.settings.icon_style, SHELL_ICONS_LIGHT);
    moment("settings-light-icons", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.settings.icon_style, SHELL_ICONS_CLASSIC);
    gfx_surface_t sleep;
    gfx_surface_init(&sleep, layer, GFX_W, GFX_H, GFX_WHITE4);
    int64_t due = shell_idle_clock(&sh, &sleep, walk);
    CHECK(due > walk && due <= walk + MINUTE);
    approve(say("idle-clock-en", "idle-clock-pl"), &(gfx_scene_t){.white = layer});
    press(&sh, OS_KEY_ESC, 0);
    times(&sh, OS_KEY_UP, 4);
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
    moment("settings-device-top", &sh);
    times(&sh, OS_KEY_DOWN, 5);
    moment("settings-device", &sh);
    int32_t card = link.card_free;
    link.card_free = LINK_CARD_FOREIGN;
    shell_link(&sh);
    moment("settings-card-foreign", &sh);
    link.card_free = card;
    shell_link(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    moment("settings-erase", &sh);
    /* Erase waits for a second Enter. */
    press(&sh, OS_KEY_RIGHT, walk);
    press(&sh, OS_KEY_ENTER, walk);
    char name[32];
    snprintf(name, sizeof name, "settings-erase-again-%s", language);
    show(name, &sh, walk + 1000 * MS);
    CHECK(sh.dialog_open);
}

static void memory_page(void)
{
    shell_t sh;
    link_request_t r;
    start(&sh, true);
    shell_time(&sh, NOW_UTC, walk);
    link.memory = (link_memory_t){.ram = 419, .page = 64, .arena = 256, .stack = 12,
                                 .flash_pages = 128, .library_pages = 45, .slot_pages = 40,
                                 .used_pages = 15, .index_pages = 1, .capacity = 32 * 1024 * 1024,
                                 .total = 31 * 1024 * 1024, .free = 18 * 1024 * 1024,
                                 .state = LINK_SD_READY, .fat = 32, .target = 32};
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_DOWN, 20);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_memory_shown(&sh));
    CHECK(shell_request(&sh, &r) && r.ask == LINK_MEMORY_LOOK);
    moment("settings-memory", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    moment("settings-flash", &sh);
    press(&sh, OS_KEY_ESC, 0);
    times(&sh, OS_KEY_DOWN, 2);
    press(&sh, OS_KEY_ENTER, 0);
    moment("settings-ram", &sh);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    moment("settings-sd", &sh);
    times(&sh, OS_KEY_DOWN, 6);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open && sh.dialog.twice && !sh.dialog.selected);
    moment("settings-format", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.dialog_open && !shell_request(&sh, &r));
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    repeat(&sh, OS_KEY_ENTER, 500 * MS);
    CHECK(sh.dialog_open && !shell_request(&sh, &r));
    press(&sh, OS_KEY_ESC, 700 * MS);
    CHECK(!sh.dialog_open && !shell_request(&sh, &r));
    press(&sh, OS_KEY_ENTER, 800 * MS);
    press(&sh, OS_KEY_RIGHT, 900 * MS);
    press(&sh, OS_KEY_ENTER, 1000 * MS);
    press(&sh, OS_KEY_ENTER, 5000 * MS); /* Too late, starts again. */
    CHECK(sh.dialog_open && !shell_request(&sh, &r));
    press(&sh, OS_KEY_ENTER, 5200 * MS);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_MEMORY_FORMAT);
    CHECK(!sh.dialog_open && !shell_request(&sh, &r));
    walk += 5300 * MS;
    link.memory.state = LINK_SD_FORMATTING;
    link.memory.progress = 43;
    shell_link(&sh);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.depth, 3);
    moment("settings-formatting", &sh);
    link.memory.state = LINK_SD_ABSENT;
    shell_link(&sh);
    times(&sh, OS_KEY_DOWN, 6);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.dialog_open && shell_request(&sh, &r) && r.ask == LINK_MEMORY_LOOK);
    times(&sh, OS_KEY_ESC, 2);
    CHECK(!shell_memory_shown(&sh) && sh.depth == 1);
}

/* The PIN: its row after Display, and its page without one and with one. */
static void screen_lock(void)
{
    shell_t sh;
    for (int pin = 0; pin < 2; pin++) {
        start(&sh, true);
        link.lock = (link_lock_t){true, pin, LINK_LOCK_MINUTE};
        press(&sh, OS_KEY_RIGHT, 0);
        press(&sh, OS_KEY_LEFT, 0);
        press(&sh, OS_KEY_ENTER, 0);
        times(&sh, OS_KEY_DOWN, 5);
        moment(pin ? "settings-lock-row" : "settings-lock-row-off", &sh);
        press(&sh, OS_KEY_ENTER, 0);
        moment(pin ? "settings-lock" : "settings-lock-off", &sh);
        if (!pin)
            continue;
        static const char *const names[] = {"settings-lock-dark", NULL, "settings-lock-five", "settings-lock-start"};
        for (int i = 0; i <= LINK_LOCK_START; i++) {
            link.lock.when = (uint8_t)i;
            shell_link(&sh);
            if (names[i])
                moment(names[i], &sh);
        }
    }
    link.lock = (link_lock_t){0};
}

/* What a build adds that takes its updates from the card: its rows of Settings and their pages. */
static bool last_error(char id[LIVE_ID], char report[SHELL_REPORT])
{
    snprintf(id, LIVE_ID, "Snake");
    snprintf(report, SHELL_REPORT,
             "0.1.0-alpha.6 cause 28\nPC 0x42021A3C\nRA 0x8202B1F0\nVA 0x00000008\nup 00:12:41");
    return true;
}

static void own_device(void)
{
    shell_t sh;
    start(&sh, true);
    link.wifi.on = link.bluetooth.on = false;
    link.fixed_firmware = link.card_update = link.usb_portal = true;
    link.internet = link.accounts = link.drive.available = true;
    link.device = (link_device_t){240, true, true, LINK_MOTION_STARTING, {0}};
    config.version = "0.1.0-alpha.6";
    config.error = last_error;
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_DOWN, 30);
    moment("device-settings", &sh);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    moment("device-portal", &sh);
    link.portal = (link_portal_t){.state = LINK_PORTAL_ON, .address = 0xc0a80117, .code = "482913"};
    shell_status(&sh, 78, 3);
    shell_link(&sh);
    press(&sh, OS_KEY_DOWN, 0);
    moment("device-portal-on", &sh);
    strcpy(link.portal.host, "sumi.local");
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    moment("device-portal-code", &sh);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_UP, 0);
    static const char *const ends[] = {"device-portal-open", "device-portal-forgotten", "device-portal-codes"};
    for (int i = 0; i < 3; i++) {
        link.portal = (link_portal_t){.state = LINK_PORTAL_FAILED, .why = (uint8_t)(LINK_PORTAL_OPEN_NETWORK + i)};
        shell_link(&sh);
        moment(ends[i], &sh);
    }
    link.portal = (link_portal_t){0};
    shell_status(&sh, 78, 0);
    shell_link(&sh);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    moment("device-update", &sh);
    static const struct {
        const char *name;
        uint8_t why;
    } whys[] = {{"device-update-no-file", LINK_UPDATE_NO_FILE},
                {"device-update-no-card", LINK_UPDATE_NO_CARD},
                {"device-update-format", LINK_UPDATE_CARD_FORMAT},
                {"device-update-invalid", LINK_UPDATE_INVALID}};
    for (int i = 0; i < 4; i++) {
        link.update = (link_update_t){.state = LINK_UPDATE_FAILED, .why = whys[i].why};
        shell_link(&sh);
        moment(whys[i].name, &sh);
    }
    link.update = (link_update_t){0};
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_device_shown(&sh));
    moment("device-top", &sh);
    times(&sh, OS_KEY_DOWN, 8);
    moment("device-parts", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_error_shown(&sh));
    moment("device-error", &sh);
    press(&sh, OS_KEY_ESC, 0);
    config.error = NULL;
    link.device.screen = link.device.keyboard = false;
    press(&sh, OS_KEY_UP, 0);
    moment("device-no-answer", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_motion_shown(&sh));
    moment("device-motion-starting", &sh);
    link.device.motion = LINK_MOTION_ON;
    link.device.tilt[0] = 12;
    link.device.tilt[1] = -87;
    link.device.tilt[2] = 1004;
    shell_link(&sh);
    moment("device-motion", &sh);
    link.device.motion = LINK_MOTION_FAILED;
    shell_link(&sh);
    moment("device-motion-failed", &sh);
    config.version = "0.1.0";
}

/* The row for apps from outside, above the one that erases everything. */
static void outside(void)
{
    shell_t sh;
    start(&sh, true);
    link.outside = link.fixed_firmware = true;
    config.error = last_error;
    type(&sh, "this dev"); /* Found by its English name in every language. */
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_device_shown(&sh));
    times(&sh, OS_KEY_DOWN, 30);
    press(&sh, OS_KEY_UP, 0);
    moment("device-outside", &sh);
    shell_go_home(&sh);
    type(&sh, "outside");
    moment("search-outside", &sh);
    link.outside = false;
    config.error = NULL;
}

/* A device whose only radio is Wi-Fi, without the store and with the portal over USB alone: every
 * screen that Wi-Fi brings, from the first start to a network that is forgotten. */
static void wifi_alone(void)
{
    shell_t sh;
    config.bluetooth = config.store = config.portal = false;
    list = games;
    config.count = 8;
    start(&sh, false);
    link.fixed_firmware = link.card_update = link.usb_portal = link.no_weather = true;
    link.internet = link.accounts = link.drive.available = true;
    press(&sh, OS_KEY_ENTER, 0);
    moment("wifi-first-looking", &sh);
    link.wifi.near_count = 3;
    link.wifi.near[0] = (link_network_t){name(say("Home", "Dom")), 3, true};
    link.wifi.near[1] = (link_network_t){name(say("Neighbours", "Sąsiedzi")), 2, true};
    link.wifi.near[2] = (link_network_t){name(say("Café", "Kawiarnia")), 1, false};
    shell_link(&sh);
    moment("wifi-first-networks", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    type(&sh, say("colorful fish", "kolorowe rybki"));
    press(&sh, OS_KEY_ENTER, 0);
    link.wifi.state = LINK_CONNECTING;
    shell_link(&sh);
    moment("wifi-first-joining", &sh);
    link.wifi.state = LINK_ONLINE;
    link.wifi.known_count = 1;
    link.wifi.known[0] = link.wifi.near[0].name;
    link.wifi.connected = 0;
    shell_link(&sh);
    shell_status(&sh, 78, 2);
    moment("wifi-first-zone", &sh);
    shell_time(&sh, NOW_UTC, walk); /* The network has answered. */
    moment("wifi-first-zone-synced", &sh);
    times(&sh, OS_KEY_ENTER, 2);
    moment("wifi-home", &sh);

    /* The launcher ends with Settings: no store before it. */
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    moment("wifi-launcher", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    moment("wifi-settings", &sh);
    times(&sh, OS_KEY_DOWN, 30);
    moment("wifi-settings-end", &sh);
    times(&sh, OS_KEY_UP, 30);
    press(&sh, OS_KEY_ENTER, 0);
    moment("wifi-page", &sh);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    moment("wifi-forget", &sh);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    shell_link(&sh);
    moment("wifi-add", &sh);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    type(&sh, say("not this one", "inne haslo"));
    press(&sh, OS_KEY_ENTER, 0);
    link.wifi.state = LINK_FAILED;
    link.wifi.reason = LINK_WRONG_PASSWORD;
    link.wifi.connected = -1;
    shell_link(&sh);
    shell_status(&sh, 78, 0);
    moment("wifi-wrong-password", &sh);
    times(&sh, OS_KEY_ESC, 2);
    times(&sh, OS_KEY_UP, 30);
    press(&sh, OS_KEY_ENTER, 0);
    link.wifi.on = false;
    link.wifi.state = LINK_OFF;
    shell_link(&sh);
    moment("wifi-off", &sh);
    press(&sh, OS_KEY_ESC, 0);
    moment("wifi-settings-off", &sh);

    /* The time page, with the clock the network has set. */
    shell_go_home(&sh);
    link.synced = (NOW_UTC / MINUTE - 2) * 60;
    type(&sh, say("time", "czas"));
    press(&sh, OS_KEY_ENTER, 0);
    moment("wifi-time", &sh);
    list = apps;
    config.count = 7;
    config.bluetooth = config.store = config.portal = true;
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

/* The covers as the packages have them, made by tools/apps/cover.py, and the time played. */
static uint8_t fishing_cover[SHELL_COVER_BYTES], snake_cover[SHELL_COVER_BYTES];
static uint8_t gameboy_cover[SHELL_COVER_BYTES], nes_cover[SHELL_COVER_BYTES];
static uint8_t p8_cover[SHELL_COVER_BYTES], snes_cover[SHELL_COVER_BYTES];
static uint8_t sms_cover[SHELL_COVER_BYTES], pce_cover[SHELL_COVER_BYTES];
static uint8_t gba_cover[SHELL_COVER_BYTES];
static bool snake_on_card; /* Read only when it is chosen, into the memory the shell lends. */
static uint16_t cover_room[SHELL_COVER_BYTES / 2];

static void read_cover(const char *game, uint8_t *out)
{
    char path[64];
    snprintf(path, sizeof path, "%s/%s", COVERS, game);
    FILE *f = fopen(path, "rb");
    CHECK(f && fread(out, 1, SHELL_COVER_BYTES, f) == SHELL_COVER_BYTES);
    if (f)
        fclose(f);
}

static const uint8_t *cover(int i, uint8_t *room)
{
    const char *english = list[i].english;
    if (!strcmp(english, "Fishing"))
        return fishing_cover;
    if (!strcmp(english, "Game Boy"))
        return gameboy_cover;
    if (!strcmp(english, "NES"))
        return nes_cover;
    if (!strcmp(english, "PICO-8"))
        return p8_cover;
    if (!strcmp(english, "SNES"))
        return snes_cover;
    if (!strcmp(english, "Sega 8-bit"))
        return sms_cover;
    if (!strcmp(english, "PC Engine"))
        return pce_cover;
    if (!strcmp(english, "GBA"))
        return gba_cover;
    if (strcmp(english, "Snake"))
        return NULL;
    if (!snake_on_card)
        return snake_cover;
    if (room)
        memcpy(room, snake_cover, SHELL_COVER_BYTES);
    return room;
}

static uint32_t played(int i)
{
    const char *english = list[i].english;
    return !strcmp(english, "Fishing") ? 2 * 3600 + 10 * 60 + 59
           : !strcmp(english, "Snake") ? 45 * 60
                                       : 0;
}

/* As the device does before each frame. */
static void lend(shell_t *sh)
{
    size_t want = shell_wants(sh);
    if (want != sh->lent_size) {
        CHECK(want <= sizeof cover_room / 2);
        shell_lend(sh, want ? cover_room : NULL, want);
    }
}

static void games_moment(const char *name, shell_t *sh)
{
    lend(sh);
    moment(name, sh);
}

/* The Games tile in the row, then the Games screen behind it, as in the design pictures:
 * Fishing chosen, Snake chosen, Snake on the card while Fishing is chosen, a game without a cover,
 * and more games than fit. */
static const app_t more_games[] = {
    {"Clock", "Zegar", &gfx_icon_clock, 0},
    {"Fishing", "Wędkowanie", &gfx_icon_radio, SHELL_GAMES},
    {"Snake", "Snake", &gfx_icon_snake, SHELL_GAMES},
    {"Chess", "Szachy", &gfx_icon_games, SHELL_GAMES},
    {"Mines", "Saper", &gfx_icon_timer, SHELL_GAMES},
    {"Tiles", "Kafelki", &gfx_icon_moon, SHELL_GAMES},
};

static void group(void)
{
    shell_t sh;
    bool pl = !strcmp(language, "pl");
    read_cover("fishing", fishing_cover);
    read_cover("snake", snake_cover);
    config.cover = cover;
    config.played = played;
    list = games;
    config.count = 8;
    start(&sh, true);
    shell_status(&sh, 80, 3);
    /* 14:05 on the clock in London too, as in the pictures. */
    shell_time(&sh, NOW_UTC + (pl ? 0 : 60 * MINUTE), walk);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_RIGHT, pl ? 1 : 2);
    moment("shell-games", &sh);
    /* In Polish, Snake comes before Wędkowanie. */
    press(&sh, OS_KEY_ENTER, 0);
    if (pl)
        press(&sh, OS_KEY_RIGHT, 0);
    games_moment("games-fishing", &sh);
    press(&sh, pl ? OS_KEY_LEFT : OS_KEY_RIGHT, 0);
    games_moment("games-snake", &sh);
    /* While the ring moves, and Right at the end of the row changes nothing. */
    press(&sh, pl ? OS_KEY_RIGHT : OS_KEY_LEFT, 0);
    lend(&sh);
    show(pl ? "games-moving-pl" : "games-moving-en", &sh, walk + 120 * 1000);
    snake_on_card = true;
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_ENTER, 0);
    if (pl)
        press(&sh, OS_KEY_RIGHT, 0);
    games_moment("games-card", &sh);
    snake_on_card = false;
    CHECK_EQ(shell_wants(&sh), SHELL_COVER_BYTES / 2);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(shell_wants(&sh), 0); /* The memory of the covers goes with the screen. */
    press(&sh, OS_KEY_ESC, 0);

    list = more_games;
    config.count = 6;
    shell_apps(&sh, 6);
    /* The launcher keeps the tile selected. */
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.group);
    /* Chess, Fishing, Mines, Snake, Tiles and Store; Kafelki, Saper, Snake, Szachy, Wędkowanie. */
    games_moment("games-no-cover", &sh);
    int waiting = shell_cover_wanted(&sh);
    CHECK(waiting >= 0);
    shell_cover_ready(&sh, waiting + 1, fishing_cover);
    CHECK(!sh.cover);
    press(&sh, OS_KEY_RIGHT, 0);
    /* A reply can arrive between the key and the next frame. */
    shell_cover_ready(&sh, waiting, fishing_cover);
    CHECK(!sh.cover);
    press(&sh, OS_KEY_LEFT, 0);
    shell_cover_ready(&sh, waiting, fishing_cover);
    CHECK(sh.cover == (const uint8_t *)cover_room);
    CHECK(!memcmp(cover_room, fishing_cover, SHELL_COVER_BYTES));
    CHECK_EQ(shell_cover_wanted(&sh), -1);
    shell_lend(&sh, NULL, 0);
    shell_cover_ready(&sh, waiting, snake_cover);
    CHECK_EQ(shell_cover_wanted(&sh), -1);
    CHECK(!memcmp(cover_room, fishing_cover, SHELL_COVER_BYTES));
    times(&sh, OS_KEY_RIGHT, 5);
    games_moment("games-store", &sh);
    times(&sh, OS_KEY_LEFT, 1);
    games_moment("games-more", &sh);
    /* The row stays where it is while the chosen game is whole. */
    times(&sh, OS_KEY_LEFT, 2);
    games_moment("games-more-left", &sh);
    /* Install a second emulator while looking at the first one's cover. */
    static const app_t installed[] = {
        {"Fishing", "Wędkowanie", &gfx_icon_radio, SHELL_GAMES},
        {"Game Boy", "Game Boy", &gfx_icon_emulators, SHELL_EMULATORS},
        {"Snake", "Wąż", &gfx_icon_snake, SHELL_GAMES},
        {"NES", "NES", &gfx_icon_games, SHELL_EMULATORS},
        {"PICO-8", "PICO-8", &gfx_icon_games, SHELL_EMULATORS},
        {"SNES", "SNES", &gfx_icon_games, SHELL_EMULATORS},
        {"Sega 8-bit", "Sega 8-bit", &gfx_icon_games, SHELL_EMULATORS},
        {"PC Engine", "PC Engine", &gfx_icon_games, SHELL_EMULATORS},
        {"GBA", "GBA", &gfx_icon_games, SHELL_EMULATORS},
    };
    read_cover("gameboy", gameboy_cover);
    read_cover("nes", nes_cover);
    read_cover("p8", p8_cover);
    read_cover("snes", snes_cover);
    read_cover("sms", sms_cover);
    read_cover("pce", pce_cover);
    read_cover("gba", gba_cover);
    list = installed;
    config.count = 3;
    start(&sh, true);
    shell_time(&sh, NOW_UTC + (pl ? 0 : 60 * MINUTE), walk);
    press(&sh, OS_KEY_ENTER, 0);
    moment("shell-emulators", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.group, SHELL_EMULATORS);
    CHECK_EQ(sh.groups[SHELL_EMULATORS].count, 1);
    config.count = 4;
    shell_apps(&sh, config.count);
    CHECK_EQ(sh.groups[SHELL_EMULATORS].count, 2);
    games_moment("emulators-gameboy", &sh);
    CHECK(sh.cover == gameboy_cover);
    times(&sh, OS_KEY_RIGHT, 1);
    games_moment("emulators-nes", &sh);
    CHECK(sh.cover == nes_cover);
    config.count = 5;
    shell_apps(&sh, config.count);
    CHECK_EQ(sh.groups[SHELL_EMULATORS].count, 3);
    times(&sh, OS_KEY_RIGHT, 1);
    games_moment("emulators-p8", &sh);
    CHECK(sh.cover == p8_cover);
    config.count = 6;
    shell_apps(&sh, config.count);
    CHECK_EQ(sh.groups[SHELL_EMULATORS].count, 4);
    times(&sh, OS_KEY_RIGHT, 1);
    games_moment("emulators-snes", &sh);
    CHECK(sh.cover == snes_cover);
    config.count = 8;
    shell_apps(&sh, config.count);
    CHECK_EQ(sh.groups[SHELL_EMULATORS].count, 6);
    times(&sh, OS_KEY_LEFT, 1);
    games_moment("emulators-sms", &sh);
    CHECK(sh.cover == sms_cover);
    times(&sh, OS_KEY_LEFT, 2);
    games_moment("emulators-pce", &sh);
    CHECK(sh.cover == pce_cover);
    config.count = 9;
    shell_apps(&sh, config.count);
    CHECK_EQ(sh.groups[SHELL_EMULATORS].count, 7);
    times(&sh, OS_KEY_LEFT, 2);
    games_moment("emulators-gba", &sh);
    CHECK(sh.cover == gba_cover);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.group, SHELL_GAMES);
    games_moment("games-native", &sh);
    CHECK(sh.cover == (pl ? snake_cover : fishing_cover));
    list = apps;
    config.count = 7;
    config.cover = NULL;
    config.played = NULL;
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

    /* The dialogs of the next start, as the system makes them. */
    char title[64], body[160];
    shell_refuse(&sh, &(ui_dialog_t){text_back_on(l, title, sizeof title, "0.1.0-alpha.2"),
                                     text_did_not_start(l, body, sizeof body, "0.1.0-alpha.3"),
                                     {text_in(l, TEXT_OK), NULL},
                                     0,
                                     false});
    moment("update-did-not-start", &sh);
    shell_answer(&sh);
    shell_refuse(&sh, &(ui_dialog_t){text_back_on(l, title, sizeof title, "0.1.0-alpha.2"),
                                     text_lost_power(l, body, sizeof body, "0.1.0-alpha.3"),
                                     {text_in(l, TEXT_OK), NULL},
                                     0,
                                     false});
    moment("update-lost-power", &sh);
    shell_refuse(&sh, &(ui_dialog_t){text_system_version(l, title, sizeof title, "0.1.0-alpha.3"),
                                     say("Updates from the card and online. Radio controlled "
                                         "from home.",
                                         "Aktualizacje z karty i z sieci. Radio sterowane z "
                                         "ekranu głównego."),
                                     {text_in(l, TEXT_OK), NULL},
                                     0,
                                     false});
    moment("update-done", &sh);
    *u = (link_update_t){0};
    config.version = "0.1.0";
}

/* --- The store, with the facts of its design pictures --- */

static const gfx_icon_t app_calculator = {icon_calculator}, app_clock = {icon_clock},
                        app_files = {icon_files}, app_notes = {icon_notes},
                        app_snake = {icon_snake};

/* Installed: by name Calculator, Clock, Files, Notes, Snake. */
static const app_t installed[] = {
    {"Calculator", "Kalkulator", &app_calculator, 0},
    {"Clock", "Zegar", &app_clock, 0},
    {"Files", "Pliki", &app_files, 0},
    {"Notes", "Notatki", &app_notes, 0},
    {"Snake", "Snake", &app_snake, 0},
};

/* What the store offers, in the order of the index. */
enum { CALCULATOR, CLOCK, FILES, FISHING, LEVEL, METRONOME, NOTES, PAINT, QR, SNAKE, OFFERED };
static link_app_t shop[OFFERED];

static void offer(int i, const char *id, const char *en, const char *pl, const uint8_t *icon, int category,
                  uint8_t state, int kb)
{
    link_app_t *a = &shop[i];
    *a = (link_app_t){.state = state,
                      .api = 3,
                      .size = (uint32_t)kb * 1024,
                      .category = (uint8_t)category,
                      .icon = icon,
                      .author = "",
                      .summary = say("Draw with the arrows, keep every picture as a BMP",
                                     "Rysuj strzałkami, każdy obrazek zostaje jako BMP")};
    strcpy(a->id, id);
    strcpy(a->name, say(en, pl));
    strcpy(a->version, "1.1.0");
    strcpy(a->have, state == LINK_APP_UPDATE      ? "1.0.1"
                    : state == LINK_APP_INSTALLED ? "1.1.0"
                                                  : "");
}

#define OFFER(i, id, en, pl, category, state, kb) offer(i, #id, en, pl, icon_##id, category, state, kb)

static void stock(void)
{
    OFFER(CALCULATOR, calculator, "Calculator", "Kalkulator", LINK_DAILY, LINK_APP_INSTALLED, 8);
    OFFER(CLOCK, clock, "Clock", "Zegar", LINK_DAILY, LINK_APP_UPDATE, 30);
    OFFER(FILES, files, "Files", "Pliki", LINK_TOOLS, LINK_APP_UPDATE, 40);
    OFFER(FISHING, fishing, "Fishing", "Wędkowanie", LINK_GAMES, LINK_APP_NEW, 41);
    OFFER(LEVEL, level, "Level", "Poziomica", LINK_DAILY, LINK_APP_NEW, 9);
    OFFER(METRONOME, metronome, "Metronome", "Metronom", LINK_SOUND, LINK_APP_NEW, 12);
    OFFER(NOTES, notes, "Notes", "Notatki", LINK_DAILY, LINK_APP_UPDATE, 20);
    OFFER(PAINT, paint, "Paint", "Rysowanie", LINK_MEDIA, LINK_APP_NEW, 23);
    OFFER(QR, qr, "QR codes", "Kody QR", LINK_TOOLS, LINK_APP_NEW, 18);
    OFFER(SNAKE, snake, "Snake", "Snake", LINK_GAMES, LINK_APP_INSTALLED, 16);
}

/* Paint as it is now. */
static void paint(uint8_t state, const char *have)
{
    shop[PAINT].state = state;
    strcpy(shop[PAINT].have, have);
}

static void store_says(shell_t *sh, uint8_t state)
{
    link.store.state = state;
    shell_link(sh);
}

static int asks(shell_t *sh, link_request_t *r)
{
    return shell_request(sh, r) ? (int)r->ask : -1;
}

enum { APPS = sizeof catalogue / sizeof *catalogue };
static link_app_t offers[APPS];

static link_app_t *offer_of(const char *id)
{
    for (int i = 0; i < APPS; i++)
        if (!strcmp(offers[i].id, id))
            return &offers[i];
    CHECK(false);
    return offers;
}

static void has(const char *id, const char *version)
{
    link_app_t *a = offer_of(id);
    a->state = strcmp(version, a->version) ? LINK_APP_UPDATE : LINK_APP_INSTALLED;
    strcpy(a->have, version);
}

/* Down to the shelf of this category, or up to the first one with -1. */
static void to_shelf(shell_t *sh, int category)
{
    times(sh, OS_KEY_UP, SHELL_SHELVES);
    if (category >= 0)
        for (int i = 0; i < SHELL_SHELVES && sh->store.shelf != SHELL_SHELVES - LINK_CATEGORIES + category; i++)
            press(sh, OS_KEY_DOWN, 0);
}

/* The whole catalogue of a release in each language: every shelf, a search, all updates in one go,
 * and room for the one that does not fit. */
static void store_catalogue(int locale)
{
    static const char *const description[] = {
        "Stations from the internet on a dial of covers",
        "Wybieraj stacje internetowe, przeglądając okładki.",
        "Интернет-радио с обложками станций.",
        "Emisoras de internet en un dial de portadas",
        "Des stations d’Internet sur un cadran de pochettes",
        "Internetradio mit Senderbildern",
    };
    static const struct {
        const char *id;
        const uint8_t *icon;
    } icons[] = {{"calculator", icon_calculator}, {"clock", icon_clock}, {"files", icon_files},
                 {"notes", icon_notes},           {"paint", icon_paint}, {"qr", icon_qr}};
    static uint16_t px[GFX_H][GFX_W];
    shell_t sh;
    link_request_t r;
    start(&sh, true);
    shell_status(&sh, 78, 3);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_LEFT, 2);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.screen == SHELL_STORE && asks(&sh, &r) == LINK_STORE_LOOK);
    for (int i = 0; i < APPS; i++) {
        link_app_t *a = &offers[i];
        *a = (link_app_t){.size = catalogue[i].kb * 1024u,
                          .category = catalogue[i].category,
                          .featured = catalogue[i].featured,
                          .fresh = catalogue[i].fresh,
                          .author = "",
                          .summary = description[locale]};
        strcpy(a->id, catalogue[i].id);
        strcpy(a->name, catalogue[i].names[locale]);
        strcpy(a->version, "1.3.0");
        for (size_t k = 0; k < sizeof icons / sizeof *icons; k++)
            if (!strcmp(a->id, icons[k].id))
                a->icon = icons[k].icon;
    }
    link.store = (link_store_t){.apps = offers, .count = APPS, .token = 17};
    store_says(&sh, LINK_STORE_READY);
    moment("store-featured", &sh);

    /* Every app is on a shelf. Its name and caption keep clear of each other, and white letters can
     * be read on its cover or on the colours of its artwork. */
    int met = 0;
    for (int category = 0; category < LINK_CATEGORIES; category++) {
        to_shelf(&sh, category);
        for (int place = -1; place != sh.store.chosen[sh.store.shelf];) {
            place = sh.store.chosen[sh.store.shelf];
            check_spacing(&sh);
            check_contrast(&sh, language);
            press(&sh, OS_KEY_RIGHT, 0);
            met++;
        }
        times(&sh, OS_KEY_LEFT, sh.store.chosen[sh.store.shelf]);
    }
    CHECK_EQ(met, APPS);
    to_shelf(&sh, LINK_KNOWLEDGE);
    moment("store-knowledge", &sh);
    if (locale == 1) {
        for (int k = 0; k < 3; k++) {
            press(&sh, OS_KEY_RIGHT, 0);
            check_glide(&sh, k, k + 1);
            walk += 2000 * MS;
        }
        moment("store-tiles", &sh);
        press(&sh, OS_KEY_RIGHT, 0);
        show("store-tiles-move-pl", &sh, walk + 90 * MS);
        to_shelf(&sh, LINK_EMULATORS);
        moment("store-emulators", &sh);
        times(&sh, OS_KEY_RIGHT, 3);
        moment("store-emulators-on", &sh);
        press(&sh, OS_KEY_DOWN, 0);
        show("store-shelf-move-pl", &sh, walk + 60 * MS);
        moment("store-sound", &sh);
        to_shelf(&sh, LINK_TOOLS);
        moment("store-last-shelf", &sh);
        type(&sh, "xyz");
        moment("store-no-results", &sh);
        press(&sh, OS_KEY_ESC, 0);
    }
    type(&sh, "ra");
    moment("store-search", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(offer_of("radio") == &offers[sh.store.app]);
    moment("store-radio", &sh);
    if (locale == 2) {
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asks(&sh, &r), LINK_STORE_INSTALL);
        link.store.done = 102400;
        store_says(&sh, LINK_STORE_DOWNLOADING);
        moment("store-downloading", &sh);
        has("radio", "1.3.0");
        store_says(&sh, LINK_STORE_DONE);
        press(&sh, OS_KEY_ESC, 0);
    } else {
        press(&sh, OS_KEY_ESC, 0);
    }
    press(&sh, OS_KEY_ESC, 0);

    /* Six updates, and one of them does not fit. */
    static const char *const updates[] = {"files", "music", "notes", "qr", "remote", "weather"};
    for (size_t i = 0; i < sizeof updates / sizeof *updates; i++)
        has(updates[i], "1.2.0");
    has("calculator", "1.3.0");
    has("nes", "1.3.0");
    has("snake", "1.3.0");
    link.store.token++;
    store_says(&sh, LINK_STORE_READY);
    to_shelf(&sh, -1);
    press(&sh, OS_KEY_DOWN, 0);
    check_spacing(&sh);
    check_contrast(&sh, "all updates");
    moment("store-updates", &sh);
    press(&sh, OS_KEY_LEFT, 0);
    moment("store-shelves", &sh);
    if (locale == 1) {
        times(&sh, OS_KEY_DOWN, 5);
        moment("store-shelves-on", &sh);
        times(&sh, OS_KEY_UP, 5);
    }
    press(&sh, OS_KEY_ENTER, 0);
    if (locale == 1) {
        show("store-shelves-close-pl", &sh, walk + 80 * MS);
        press(&sh, OS_KEY_RIGHT, 0);
        moment("store-update-one", &sh);
        press(&sh, OS_KEY_LEFT, 0);
    }
    press(&sh, OS_KEY_ENTER, 0);
    for (int i = 0; asks(&sh, &r) == LINK_STORE_INSTALL; i++) {
        link_app_t *a = &offers[r.app];
        link.store.app = r.app;
        link.store.done = a->size * 6 / 10;
        store_says(&sh, LINK_STORE_DOWNLOADING);
        if (i == 2)
            moment("store-update-all", &sh);
        store_says(&sh, LINK_STORE_WRITING);
        if (i == 3 && locale == 1)
            moment("store-update-all-writes", &sh);
        if (a == offer_of("remote")) {
            link.store.on_card = false;
            link.store.need_kb = catalogue[a - offers].kb + 60;
            link.store.most_kb = 64;
            link.store.why = LINK_STORE_NO_ROOM;
            store_says(&sh, LINK_STORE_FAILED);
        } else {
            has(a->id, a->version);
            store_says(&sh, LINK_STORE_DONE);
        }
    }
    pixels(&sh, walk, px); /* From here on the queue rises. */
    if (locale == 1)
        show("store-result-moves-pl", &sh, walk + 80 * MS);
    moment("store-result", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    moment("store-room", &sh);
    if (locale == 1) {
        press(&sh, OS_KEY_ENTER, 0);
        moment("store-room-remove", &sh);
        press(&sh, OS_KEY_RIGHT, 0);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(asks(&sh, &r), LINK_STORE_REMOVE);
        offers[r.app].state = LINK_APP_NEW;
        link.store.most_kb = 256;
        store_says(&sh, LINK_STORE_DONE);
        CHECK(asks(&sh, &r) == LINK_STORE_INSTALL && &offers[r.app] == offer_of("remote"));
        link.store.done = 0;
        store_says(&sh, LINK_STORE_DOWNLOADING);
        moment("store-update-last", &sh);
        has("remote", "1.3.0");
        store_says(&sh, LINK_STORE_DONE);
        pixels(&sh, walk, px); /* From here on the queue rises. */
        moment("store-all-new", &sh);
    }
    link.store = (link_store_t){0};
}

/* An app from outside the project: its author, new and with an update, and the longest one there
 * can be, which loses its end and never the version. */
static void store_author(int locale)
{
    static const char *const summary[] = {
        "Slide the tiles and join equal numbers up to 2048",
        "Przesuwaj kafelki i łącz równe liczby aż do 2048",
        "Сдвигайте плитки и складывайте числа до 2048",
        "Desliza y une las fichas hasta llegar a 2048",
        "Faites glisser et fusionnez les tuiles jusqu’à 2048",
        "Gleiche Steine verschieben und bis 2048 verbinden",
    };
    static link_app_t game;
    shell_t sh;
    start(&sh, true);
    shell_status(&sh, 78, 3);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_LEFT, 2);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.screen, SHELL_STORE);
    static char author[32];
    strcpy(author, "KikyTokamuro");
    game = (link_app_t){.id = "2048", .name = "2048", .author = author, .summary = summary[locale],
                        .version = "1.0.0", .size = 12 * 1024};
    link.store = (link_store_t){.apps = &game, .count = 1, .token = 23};
    store_says(&sh, LINK_STORE_READY);
    press(&sh, OS_KEY_ENTER, 0);
    moment("store-author", &sh);
    game.state = LINK_APP_UPDATE;
    strcpy(game.have, "10.12.10");
    strcpy(game.version, "10.12.11");
    shell_link(&sh);
    moment("store-author-update", &sh);
    memset(author, 'W', sizeof author - 1);
    shell_link(&sh);
    moment("store-author-long", &sh);
    link.store = (link_store_t){0};
}

static void store(void)
{
    shell_t sh;
    link_request_t r;
    link_store_t *st = &link.store;
    list = installed;
    config.count = 5;
    start(&sh, true);
    shell_status(&sh, 78, 3);
    shell_time(&sh, NOW_UTC + (strcmp(language, "pl") ? 60 * MINUTE : 0), walk);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_LEFT, 2);
    moment("store-launcher", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asks(&sh, &r), LINK_STORE_LOOK);

    shell_status(&sh, 78, 0);
    store_says(&sh, LINK_STORE_CONNECTING);
    moment("store-connecting", &sh);
    shell_status(&sh, 78, 3);
    store_says(&sh, LINK_STORE_CHECKING);
    moment("store-checking", &sh);
    shell_status(&sh, 78, 0);
    store_says(&sh, LINK_STORE_OFFLINE);
    moment("store-no-wifi", &sh);
    store_says(&sh, LINK_STORE_UNREACHABLE);
    moment("store-github", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asks(&sh, &r), LINK_STORE_LOOK);

    /* An index with nothing this device can show. */
    st->apps = shop;
    st->count = 0;
    shell_status(&sh, 78, 3);
    store_says(&sh, LINK_STORE_READY);
    moment("store-empty", &sh);

    /* Without featured or new apps the updates come first. */
    stock();
    st->apps = shop;
    st->count = OFFERED;
    shell_status(&sh, 78, 3);
    store_says(&sh, LINK_STORE_READY);
    to_shelf(&sh, LINK_DAILY);
    moment("store-on-device", &sh);

    /* Paint in each of its states. */
    to_shelf(&sh, LINK_MEDIA);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.store.app, PAINT);
    moment("store-install", &sh);
    shop[PAINT].card = true;
    shell_link(&sh);
    moment("store-install-card", &sh);
    paint(LINK_APP_UPDATE, "1.0.1");
    shell_link(&sh);
    moment("store-update-card", &sh);
    shop[PAINT].card = false;
    shell_link(&sh);
    moment("store-update", &sh);
    paint(LINK_APP_INSTALLED, "1.1.0");
    shell_link(&sh);
    moment("store-installed", &sh);
    paint(LINK_APP_TOO_NEW, "");
    shell_link(&sh);
    moment("store-newer", &sh);

    /* Installed as it downloads, then the button that opens it. */
    paint(LINK_APP_NEW, "");
    shell_link(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(asks(&sh, &r) == LINK_STORE_INSTALL && r.app == PAINT);
    st->app = PAINT;
    st->done = 12300;
    store_says(&sh, LINK_STORE_DOWNLOADING);
    moment("store-downloading", &sh);
    store_says(&sh, LINK_STORE_WRITING);
    moment("store-installing", &sh);
    paint(LINK_APP_INSTALLED, "1.1.0");
    store_says(&sh, LINK_STORE_DONE);
    moment("store-done", &sh);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(asks(&sh, &r), LINK_STORE_CLOSE);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);

    /* What goes wrong shows over the page of the app. */
    paint(LINK_APP_NEW, "");
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(asks(&sh, &r), LINK_STORE_LOOK);
    store_says(&sh, LINK_STORE_READY);
    to_shelf(&sh, LINK_MEDIA);
    press(&sh, OS_KEY_ENTER, 0);
    static const struct {
        uint8_t why;
        const char *name;
    } failures[] = {{LINK_STORE_NO_ROOM, "store-no-space"},
                    {LINK_STORE_CUT, "store-interrupted"},
                    {LINK_STORE_DAMAGED, "store-mismatch"},
                    {LINK_STORE_CARD_ERROR, "store-card-error"},
                    {LINK_STORE_CARD_FOREIGN, "store-card-foreign"}};
    st->need_kb = 64;
    st->most_kb = 32;
    for (size_t i = 0; i < sizeof failures / sizeof *failures; i++) {
        shop[PAINT].card = failures[i].why >= LINK_STORE_CARD_ERROR;
        press(&sh, OS_KEY_ENTER, 0);
        CHECK(asks(&sh, &r) == LINK_STORE_INSTALL && r.app == PAINT);
        store_says(&sh, LINK_STORE_DOWNLOADING);
        st->why = failures[i].why;
        store_says(&sh, LINK_STORE_FAILED);
        moment(failures[i].name, &sh);
        press(&sh, OS_KEY_ENTER, 0);
    }

    /* A package not managed by the store cannot be replaced. */
    shop[PAINT].card_foreign = true;
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open && asks(&sh, &r) < 0);
    press(&sh, OS_KEY_ENTER, 0);
    shop[PAINT].card_foreign = false;
    shop[PAINT].card_error = true;
    paint(LINK_APP_INSTALLED, "");
    shell_link(&sh);
    press(&sh, OS_KEY_RIGHT, 0);
    CHECK(sh.store.button == 0);
    shop[PAINT].card_error = false;
    shop[PAINT].card = false;

    /* Removing asks first. */
    paint(LINK_APP_INSTALLED, "1.1.0");
    shell_link(&sh);
    press(&sh, OS_KEY_RIGHT, 0);
    shell_status(&sh, 78, 0);
    press(&sh, OS_KEY_ENTER, 0);
    moment("store-remove", &sh);
    /* Enter at once keeps the app. */
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!sh.dialog_open && asks(&sh, &r) < 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(sh.dialog_open);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(asks(&sh, &r) == LINK_STORE_REMOVE && r.app == PAINT);
    paint(LINK_APP_NEW, "");
    shell_status(&sh, 78, 3);
    store_says(&sh, LINK_STORE_DONE);
    press(&sh, OS_KEY_ENTER, 0); /* From its shelf to its page again. */
    CHECK_EQ(sh.store.app, PAINT);

    /* Card removal has its own confirmation and waits for a result. */
    shop[PAINT].card = true;
    for (int i = 0; i < 2; i++) {
        paint(LINK_APP_INSTALLED, "1.1.0");
        shell_link(&sh);
        press(&sh, OS_KEY_RIGHT, 0);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK(sh.dialog_open);
        if (!i)
            moment("store-remove-card", &sh);
        press(&sh, OS_KEY_RIGHT, 0);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK(asks(&sh, &r) == LINK_STORE_REMOVE && r.app == PAINT);
        store_says(&sh, LINK_STORE_WRITING);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK(asks(&sh, &r) < 0);
        if (!i) {
            moment("store-removing-card", &sh);
            st->why = LINK_STORE_CARD_ERROR;
            store_says(&sh, LINK_STORE_FAILED);
            CHECK(sh.dialog_open);
            press(&sh, OS_KEY_ENTER, 0);
            press(&sh, OS_KEY_ENTER, 0);
        } else {
            paint(LINK_APP_NEW, "");
            store_says(&sh, LINK_STORE_DONE);
            CHECK(!sh.dialog_open);
        }
    }

    /* All updates, one after the other. */
    to_shelf(&sh, -1);
    press(&sh, OS_KEY_ENTER, 0);
    int first = strcmp(language, "pl") ? CLOCK : NOTES;
    CHECK(asks(&sh, &r) == LINK_STORE_INSTALL && r.app == first);
    st->app = (uint8_t)first;
    store_says(&sh, LINK_STORE_DOWNLOADING);
    shop[first].state = LINK_APP_INSTALLED;
    store_says(&sh, LINK_STORE_DONE);
    CHECK(asks(&sh, &r) == LINK_STORE_INSTALL && r.app == FILES);
    st->app = FILES;
    store_says(&sh, LINK_STORE_DOWNLOADING);

    /* Going home stops it and lets the list go. */
    shell_go_home(&sh);
    CHECK_EQ(asks(&sh, &r), LINK_STORE_STOP);
    CHECK_EQ(asks(&sh, &r), LINK_STORE_CLOSE);
    link.store = (link_store_t){0};
    list = apps;
    config.count = 7;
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
    *p = (link_portal_t){.state = LINK_PORTAL_ON,
                         .address = 192u << 24 | 168u << 16 | 1u << 8 | 23,
                         .code = "482913"};
    shell_link(&sh);
    moment("portal-code", &sh);
    strcpy(p->host, "sumi.local");
    shell_link(&sh);
    moment("portal-code-named", &sh);
    press(&sh, OS_KEY_ESC, 0);
    moment("portal-on", &sh);
    *p = (link_portal_t){.state = LINK_PORTAL_FAILED, .why = LINK_PORTAL_NO_WIFI};
    shell_link(&sh);
    moment("portal-no-network", &sh); /* None was ever added. */
    link.wifi.known_count = 1;
    shell_link(&sh);
    moment("portal-failed", &sh);
    p->why = LINK_PORTAL_WIFI_OFF;
    shell_link(&sh);
    moment("portal-wifi-off", &sh);
    link.wifi.known_count = 0;
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL && r.on);
    *p = (link_portal_t){0};
}

/* An optional transport, with no change to the regular Wi-Fi screen above. */
static void usb_portal(void)
{
    shell_t sh;
    link_request_t r;
    link_portal_t *p = &link.portal;
    start(&sh, true);
    link.portal_usb_available = true;
    link.wifi.on = false;
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_DOWN, 9);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_DOWN, 0);
    moment("portal-usb-off", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL_USB && r.on);
    CHECK(!shell_request(&sh, &r));
    *p = (link_portal_t){.state = LINK_PORTAL_STARTING, .usb = true};
    shell_link(&sh);
    moment("portal-usb-starting", &sh);
    p->state = LINK_PORTAL_ON;
    p->address = 192u << 24 | 168u << 16 | 77u << 8 | 1;
    strcpy(p->code, "048203");
    strcpy(p->host, "sumi.local");
    shell_link(&sh);
    moment("portal-usb-code", &sh);
    press(&sh, OS_KEY_ESC, 0);
    moment("portal-usb-on", &sh);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!shell_request(&sh, &r)); /* No Wi-Fi start while USB owns the portal. */
    times(&sh, OS_KEY_DOWN, 2);
    press(&sh, OS_KEY_ENTER, 0);
    p->state = LINK_PORTAL_FAILED;
    p->why = LINK_PORTAL_USB_DISCONNECTED;
    shell_link(&sh);
    moment("portal-usb-failed", &sh);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL_USB && r.on);
    p->state = LINK_PORTAL_STARTING;
    shell_link(&sh);
    press(&sh, OS_KEY_ESC, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL_USB && !r.on);
    *p = (link_portal_t){0};
    shell_link(&sh);
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_PORTAL && r.on);
    p->state = LINK_PORTAL_STARTING;
    shell_link(&sh);
    press(&sh, OS_KEY_ESC, 0);
    moment("portal-usb-wifi", &sh);
    press(&sh, OS_KEY_DOWN, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(!shell_request(&sh, &r)); /* Likewise while the Wi-Fi server starts. */
}

/* What the drive says in every state, in the order of its screens. */
static const struct {
    const char *name;
    link_drive_t facts;
} drives[] = {
    {"drive-starting", {.state = LINK_DRIVE_STARTING}},
    {"drive-waiting", {.state = LINK_DRIVE_WAITING}},
    {"drive-on", {.state = LINK_DRIVE_ON, .used = true, .written = 1023}},
    {"drive-writing", {.state = LINK_DRIVE_ON, .used = true, .writing = true, .written = 86527}},
    {"drive-written", {.state = LINK_DRIVE_ON, .used = true, .written = 86016}},
    {"drive-quiet", {.state = LINK_DRIVE_QUIET, .used = true, .written = 86016}},
    {"drive-returning", {.state = LINK_DRIVE_RETURNING, .written = 86016}},
    {"drive-ejected", {.state = LINK_DRIVE_BACK, .why = LINK_DRIVE_EJECTED}},
    {"drive-torn", {.state = LINK_DRIVE_BACK, .why = LINK_DRIVE_TORN}},
    {"drive-lost", {.state = LINK_DRIVE_BACK, .why = LINK_DRIVE_LOST}},
    {"drive-no-card", {.state = LINK_DRIVE_FAILED, .why = LINK_DRIVE_NO_CARD}},
    {"drive-busy", {.state = LINK_DRIVE_FAILED, .why = LINK_DRIVE_BUSY}},
    {"drive-no-usb", {.state = LINK_DRIVE_FAILED, .why = LINK_DRIVE_NO_USB}},
};

/* With the first frame, from which on the card moves. */
static void drive_says(shell_t *sh, link_drive_t facts)
{
    gfx_surface_t s;
    gfx_scene_t scene;
    facts.available = true;
    link.drive = facts;
    shell_link(sh);
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    shell_draw(sh, &s, &scene, walk);
}

/* The card as a USB drive: the row, every state, the question and the card on its way. */
static void drive(void)
{
    shell_t sh;
    link_request_t r;
    char full[48];
    /* Without radios it follows what is left of the page, as on a build with one firmware. */
    config.wifi = config.bluetooth = config.store = config.portal = false;
    start(&sh, true);
    link.fixed_firmware = link.drive.available = true;
    shell_status(&sh, 78, 0);
    type(&sh, say("usb", "pend"));
    moment("drive-found", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.edit, 7);
    press(&sh, OS_KEY_ESC, 0);
    moment("drive-row-alone", &sh);
    config.wifi = config.bluetooth = config.store = config.portal = true;

    start(&sh, true);
    link.drive.available = true;
    shell_status(&sh, 78, 3);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    times(&sh, OS_KEY_DOWN, 10);
    moment("drive-row", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    moment("drive-off", &sh);
    drive_says(&sh, (link_drive_t){.music = true});
    press(&sh, OS_KEY_ENTER, 0);
    moment("drive-music", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_DRIVE && r.on);
    for (size_t i = 0; i < sizeof drives / sizeof *drives; i++) {
        drive_says(&sh, drives[i].facts);
        moment(drives[i].name, &sh);
        if (drives[i].facts.state == LINK_DRIVE_QUIET) {
            press(&sh, OS_KEY_ENTER, 0);
            moment("drive-ask", &sh);
            press(&sh, OS_KEY_RIGHT, 0);
            press(&sh, OS_KEY_ENTER, 0);
            CHECK(shell_request(&sh, &r) && r.ask == LINK_DRIVE && !r.on);
        }
    }

    /* Halfway to the computer. */
    drive_says(&sh, (link_drive_t){.state = LINK_DRIVE_WAITING});
    moment("drive-waiting", &sh);
    drive_says(&sh, (link_drive_t){.state = LINK_DRIVE_ON, .used = true});
    int64_t half = walk;
    while (ui_spring_at(&sh.scroll, half) < 0.5f)
        half += MS;
    snprintf(full, sizeof full, "drive-halfway-%s", language);
    show(full, &sh, half);
    drive_says(&sh, (link_drive_t){.state = LINK_DRIVE_BACK});
    press(&sh, OS_KEY_ESC, 0);
    CHECK(shell_request(&sh, &r) && r.ask == LINK_DRIVE_CLOSE);
    moment("drive-row", &sh);
}

/* What the choice of system says in every state. */
static const struct {
    const char *name;
    link_guest_t facts;
} guests[] = {
    {"guest-empty", {.card = true}},
    {"guest-no-card", {0}},
    {"guest-reading", {.state = LINK_GUEST_READING, .percent = 62}},
    {"guest-found", {.state = LINK_GUEST_FOUND, .takes = 2355, .give = 3, .warned = true}},
    {"guest-found-one", {.state = LINK_GUEST_FOUND, .takes = 1434, .give = 1, .warned = true}},
    {"guest-found-none", {.state = LINK_GUEST_FOUND, .takes = 1434, .warned = true}},
    {"guest-copying", {.state = LINK_GUEST_COPYING, .percent = 46, .done = 1024, .size = 2150}},
    {"guest-ready", {.state = LINK_GUEST_READY, .here = true}},
    {"guest-leaving", {.state = LINK_GUEST_LEAVING, .here = true}},
    {"guest-removing", {.state = LINK_GUEST_REMOVING, .here = true}},
    {"guest-moving", {.state = LINK_GUEST_MOVING, .percent = 30}},
    {"guest-restarting", {.state = LINK_GUEST_RESTARTING}},
    {"guest-cut", {.state = LINK_GUEST_CUT}},
    {"guest-back", {.state = LINK_GUEST_BACK, .why = LINK_GUEST_STOPPED, .here = true}},
    {"guest-back-broken", {.state = LINK_GUEST_BACK, .why = LINK_GUEST_NO_START, .here = true}},
    {"guest-in-way", {.state = LINK_GUEST_IN_WAY, .here = true}},
    {"guest-not-firmware", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_NOT_FIRMWARE}},
    {"guest-other-chip", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_OTHER_CHIP}},
    {"guest-damaged", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_DAMAGED}},
    {"guest-encrypted", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_ENCRYPTED}},
    {"guest-unsupported", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_UNSUPPORTED}},
    {"guest-too-large", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_TOO_LARGE, .takes = 6349, .most = 4800}},
    {"guest-card-gone", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_NO_CARD}},
    {"guest-card-error", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_CARD_ERROR}},
    {"guest-flash", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_FLASH}},
    {"guest-settling", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_SETTLING}},
    {"guest-busy", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_BUSY}},
    {"guest-no-start", {.state = LINK_GUEST_FAILED, .why = LINK_GUEST_NO_START, .here = true}},
};
static link_guest_t another;

static void guest_says(shell_t *sh, link_guest_t facts)
{
    static const link_guest_file_t files[] = {
        {"Metronome Deluxe 2.bin", 1468006}, {"synth.bin", 2202009}, {"terminal.bin", 891289}, {"zoo.bin", 1048576}};
    another = facts;
    another.files = files;
    strcpy(another.name, "Tools");
    strcpy(another.file, "synth.bin");
    link.guest = &another;
    shell_link(sh);
}

/* Another firmware: the row, the list, every state, the warning and the questions. */
static void guest(bool all)
{
    shell_t sh;
    start(&sh, true);
    link.guest_page = true;
    link.guest = NULL;
    shell_status(&sh, 78, 3);
    type(&sh, say("boot", "wyb"));
    moment("guest-search", &sh);
    press(&sh, OS_KEY_ENTER, 0);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.edit, 8); /* Not before the system has answered. */
    guest_says(&sh, (link_guest_t){.card = true, .here = true, .count = 4});
    moment("guest-list", &sh);
    times(&sh, OS_KEY_DOWN, 5);
    moment("guest-list-end", &sh);
    times(&sh, OS_KEY_UP, 4);
    press(&sh, OS_KEY_BACKSPACE, 0);
    moment("guest-remove", &sh);
    press(&sh, OS_KEY_ESC, 0);
    for (size_t i = 0; all && i < sizeof guests / sizeof *guests; i++) {
        guest_says(&sh, guests[i].facts);
        moment(guests[i].name, &sh);
    }
    guest_says(&sh, (link_guest_t){.state = LINK_GUEST_FOUND, .takes = 2355, .give = 3, .aside = true, .here = true});
    press(&sh, OS_KEY_ENTER, 0);
    moment("guest-warning", &sh);
    press(&sh, OS_KEY_RIGHT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    moment("guest-restart", &sh);
    guest_says(&sh, (link_guest_t){.state = LINK_GUEST_CUT});
    guest_says(&sh, (link_guest_t){.state = LINK_GUEST_FOUND, .warned = true, .here = true});
    press(&sh, OS_KEY_ENTER, 0);
    moment("guest-replace", &sh);
    guest_says(&sh, (link_guest_t){.state = LINK_GUEST_CUT});
    guest_says(&sh, (link_guest_t){.state = LINK_GUEST_LOSE, .warned = true, .takes = 2355, .give = 3, .lose = 2});
    moment("guest-lose", &sh);

    /* At the start, with the seconds. */
    link.guest = NULL;
    start(&sh, true);
    link.guest_page = true;
    shell_status(&sh, 78, 3);
    shell_choose(&sh, false, walk);
    guest_says(&sh, (link_guest_t){.card = true, .here = true, .count = 2});
    moment("guest-start", &sh);
    link.guest = NULL;
    link.guest_page = false;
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
    face = SHELL_WEATHER;
    start(&sh, true);
    shell_status(&sh, 78, 3);
    shell_time(&sh, NOW_UTC, walk);
    moment("home-weather-empty", &sh);
    sh.forecast = (os_forecast_t){.place = {"Gdańsk", 54352, 18647},
                                  .first = 1797512400,
                                  .hours = {{4, 90, 61}, {4, 88, 61}, {4, 75, 61},
                                            {3, 60, 61}, {3, 25, 3}, {2, 0, 0}}};
    shell_redraw(&sh);
    moment("home-weather", &sh);
    face = SHELL_AGENDA;
    start(&sh, true);
    shell_status(&sh, 78, 3);
    shell_time(&sh, NOW_UTC + local, walk);
    moment("home-agenda-empty", &sh);
    static const char calendar[LIVE_ID] = "calendar";
    os_card_t event = {.title = say("Dentist", "Dentysta"),
                       .line = say("Today at 16:30", "Dziś o 16:30"),
                       .start = walk, .end = walk + 30 * MINUTE};
    shell_card(&sh, calendar, &event, walk);
    moment("home-agenda", &sh);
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
    static const ui_dialog_t missing = {"Snake is not here yet",
                                        "It comes with a later version of SumiOS.",
                                        {"OK", NULL},
                                        0,
                                        false};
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
        memory_page();
        update_page();
        own_device();
        wifi_alone();
        portal();
        usb_portal();
        drive();
        guest(true);
        store();
        group();
        live();
    }
    strangers();
    for (int i = 0; i < LOCALES; i++) {
        language = locales[i];
        if (i > 2) {
            first_start();
            guest(false);
        }
        store_catalogue(i);
        store_author(i);
        outside();
        screen_lock();
    }
    TEST_END();
}
