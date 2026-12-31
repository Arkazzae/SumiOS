/* Every system screen against its approved picture. If a change is intended, copy the new picture
 * from build/pictures over the old one. */
#include <string.h>

#include "gfx/color.h"
#include "gfx/path.h"
#include "gfx/shape.h"
#include "screen.h"
#include "ui/boot.h"
#include "ui/dialog.h"
#include "ui/home.h"
#include "ui/launcher.h"
#include "ui/list.h"
#include "ui/search.h"
#include "ui/track.h"

static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];

static gfx_surface_t blank(void)
{
    gfx_surface_t s;
    memset(layer, 0, sizeof layer);
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    return s;
}

static void show(const char *name, gfx_scene_t scene)
{
    scene.white = layer;
    approve(name, &scene);
}

static const ui_status_t bar = {"14:05", 3, 78, false, false, false}, plain = {NULL, 3, 78, false, false, false};

static void boot(void)
{
    gfx_surface_t s = blank();
    ui_boot(&s, UI_FRAC(0.45));
    show("boot", (gfx_scene_t){0});
    s = blank();
    ui_boot(&s, 0);
    show("boot-start", (gfx_scene_t){0});
}

static void status(void)
{
    static const struct {
        const char *name;
        ui_status_t status;
    } cases[] = {
        {"status-weak", {"Thu 17 Dec", 1, 0, false, false, false}},
        {"status-fair", {"A very long line of text that has to end before the icons", 2, 100, false, false, false}},
        {"status-bell", {"A very long line of text that has to end before the icons", 2, 100, true, false, false}},
        {"status-bell-offline", {"14:05", 0, 100, true, false, false}},
        {"status-lock-bell", {"A very long line of text that has to end before the icons", 2, 100, true, true, false}},
        {"status-lock-bell-offline", {"A very long line of text that has to end before the icons", 0, 100, true, true, false}},
        {"status-offline", {NULL, 0, 150, false, false, false}},
        {"status-portal", {"A very long line of text that has to end before the icons", 3, 78, false, false, true}},
        {"status-portal-bell", {"A very long line of text that has to end before the icons", 3, 78, true, true, true}},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        gfx_surface_t s = blank();
        ui_status(&s, &cases[i].status);
        show(cases[i].name, (gfx_scene_t){0});
    }
}

/* The timer card of the design: an orange square with a ring and the time left. */
static uint16_t timer_pixels[96 * 96];
static const gfx_backdrop_t timer_backdrop = {{
    {{122, 56, 6}, {108, 55, 5}, {101, 56, 5}, {108, 65, 5}, {111, 72, 6}},
    {{102, 47, 5}, {91, 46, 5}, {83, 46, 4}, {87, 53, 4}, {93, 60, 5}},
    {{66, 30, 3}, {58, 30, 3}, {53, 30, 3}, {56, 34, 3}, {59, 39, 3}},
}};

static gfx_image_t timer_picture(void)
{
    gfx_surface_t s;
    gfx_surface_init(&s, timer_pixels, 96, 96, GFX_RGB565);
    gfx_clear(&s, gfx_rgb(0xff, 0x8a, 0x00));
    gfx_ink_t dark = {gfx_rgb(0xb8, 0x56, 0), 255}, white = {0xffff, 255};
    gfx_arc(&s, GFX_FX(48), GFX_FX(48), GFX_FX(34), GFX_FX(9), 0, 65536, dark);
    gfx_arc(&s, GFX_FX(48), GFX_FX(48), GFX_FX(34), GFX_FX(9), 0, 65536 * 272 / 600, white);
    gfx_style_t st = {&gfx_font_inter_19_700, GFX_CENTER, 0, {gfx_rgb(0x1a, 0x0b, 0), 255}};
    gfx_text(&s, 48, 55, "4:32", 4, &st);
    return (gfx_image_t){timer_pixels, 96, 96, 96};
}

static void home(const char *name, const ui_home_t *h)
{
    ui_home_layers_t layers;
    gfx_scene_t scene = {0};
    gfx_surface_t s = blank();
    ui_home(&s, h);
    ui_home_scene(h, &layers, &scene);
    show(name, scene);
}

static void homes(void)
{
    ui_card_t timer = {timer_picture(),      &timer_backdrop, "Pasta", "Timer",
                       UI_FRAC(272.0 / 600), false,           NULL};
    ui_card_t black = {
        timer.picture, NULL, "A title much too long for the card", "Second line, also long", -1,
        false,         NULL};
    ui_home_t h = {
        .status = {"Thu 17 Dec", 3, 78, false, false, false}, .time = "14:05", .date = "Thursday, 17 December"};
    home("home-quiet", &h);
    h.notice = "Battery low, 10%";
    h.status.battery = 10;
    home("home-low", &h);
    h.notice = NULL;
    h.status.battery = 78;
    h.card = &timer;
    h.live = UI_ONE;
    home("home-timer", &h);
    h.next = &timer;
    home("home-next", &h);
    h = (ui_home_t){.status = {"Thu 17 Dec", 2, 40, false, false, false},
                    .time = "9:41",
                    .date = "Thursday, 17 December",
                    .notice = "Ignored",
                    .card = &black,
                    .live = UI_ONE};
    home("home-black", &h);
    /* Halfway still shows the nearer end. */
    h.live = UI_ONE / 2 - 1;
    home("home-black-quiet", &h);
}

static const ui_app_t apps[12] = {
    {"Clock", &gfx_icon_clock},           {"Weather", &gfx_icon_weather},
    {"Files", &gfx_icon_files},           {"Music", &gfx_icon_music},
    {"Notes", &gfx_icon_notes},           {"Snake", &gfx_icon_snake},
    {"Calculator", &gfx_icon_calculator}, {"Terminal", &gfx_icon_terminal},
    {"Recorder", &gfx_icon_recorder},     {"Remote", &gfx_icon_remote},
    {"Store", &gfx_icon_store},           {"Settings", &gfx_icon_settings},
};

/* The tiles of a row of `count` apps that wraps, around `position`. */
static ui_launcher_t row(const ui_app_t *list, int count, ui_frac_t position)
{
    ui_launcher_t l = {.status = bar, .frac = position & (UI_ONE - 1)};
    int first = (position - l.frac) / UI_ONE - 3;
    for (int k = 0; count && k < UI_LAUNCHER_TILES; k++)
        l.tiles[k] = list[((first + k) % count + count) % count];
    return l;
}

static void launcher(const char *name, const ui_app_t *list, int count, ui_frac_t position)
{
    gfx_surface_t s = blank();
    ui_launcher_t l = row(list, count, position);
    ui_launcher(&s, &l);
    show(name, (gfx_scene_t){0});
}

static void launchers(void)
{
    launcher("launcher", apps, 12, UI_FRAC(3));
    launcher("launcher-between", apps, 12, UI_FRAC(3.3));
    launcher("launcher-one", apps, 1, UI_FRAC(-0.25));
    launcher("launcher-none", apps, 0, UI_FRAC(5));

    /* A row of UI_LAUNCHER_WRAPS apps shows no app twice: of two places that far apart, the one
     * 2.5 places away or more is off the screen. */
    static uint8_t empty[sizeof layer];
    gfx_surface_t s = blank();
    ui_launcher(&s, &(ui_launcher_t){.status = bar});
    memcpy(empty, layer, sizeof layer);
    for (ui_frac_t frac = 0; frac < UI_ONE; frac += UI_ONE / 64) {
        ui_launcher_t far = row(apps, 12, frac);
        for (int k = 0; k < UI_LAUNCHER_TILES; k++) {
            int32_t d = (k - 3) * UI_ONE - frac;
            if (d > -UI_FRAC(2.5) && d < UI_FRAC(2.5))
                far.tiles[k].name = NULL;
        }
        s = blank();
        ui_launcher(&s, &far);
        CHECK(!memcmp(layer, empty, sizeof layer));
    }
}

static void searches(void)
{
    static const ui_result_t found[] = {
        {&gfx_icon_music, "Music", "App"},
        {&gfx_icon_mute, "Mute", "Setting"},
        {&gfx_icon_notes, "Museum", "Note"},
        {&gfx_icon_file, "Never drawn", "File"},
    };
    gfx_surface_t s = blank();
    ui_search(&s, &(ui_search_t){"mu", "sic", NULL, found, 4, 0});
    show("search", (gfx_scene_t){0});
    s = blank();
    ui_search(&s, &(ui_search_t){"mussic", NULL, "No results. Did you mean:", found, 1, 0});
    show("search-none", (gfx_scene_t){0});
    s = blank();
    ui_search(&s, &(ui_search_t){"", NULL, NULL, NULL, 0, 0});
    show("search-empty", (gfx_scene_t){0});
}

static const ui_row_t settings_rows[] = {
    {&gfx_icon_wifi, "Wi-Fi", "Home", UI_NO_SWITCH, 0, false},
    {&gfx_icon_bluetooth, "Bluetooth", "Off", UI_NO_SWITCH, 0, false},
    {&gfx_icon_moon, "Display", "70%", UI_NO_SWITCH, 0, false},
    {&gfx_icon_sound, "Sound", "62", UI_NO_SWITCH, 0, false},
    {&gfx_icon_lock, "Lock with a code after the screen turns off", NULL, UI_SWITCH_ON, 0, false},
    {&gfx_icon_mute, "Silent", NULL, UI_SWITCH_OFF, 0, false},
    {NULL, "Without an icon", "A long value that is cut", UI_NO_SWITCH, 0, false},
};

static void settings(gfx_surface_t *s, int selected, ui_frac_t scroll)
{
    *s = blank();
    ui_list(s, &(ui_list_t){plain, "Settings", settings_rows, 7, selected, scroll});
}

static void lists(void)
{
    gfx_surface_t s;
    settings(&s, 0, 0);
    show("settings", (gfx_scene_t){0});
    settings(&s, 4, UI_FRAC(2.6));
    show("settings-scrolled", (gfx_scene_t){0});
    settings(&s, 5, UI_FRAC(3));
    show("settings-switch", (gfx_scene_t){0});

    /* Rows stay inside a clip the caller set, which comes back afterwards. */
    gfx_rect_t half = {0, 0, GFX_W, 80};
    s = blank();
    gfx_surface_clip(&s, &half);
    ui_list(&s, &(ui_list_t){plain, "Settings", settings_rows, 7, 1, UI_FRAC(-0.5)});
    CHECK(!memcmp(&s.clip, &half, sizeof half));
    show("settings-clipped", (gfx_scene_t){0});
}

static const ui_dialog_t wifi_off = {
    "Turn off Wi-Fi?", "Weather won\xe2\x80\x99t update.", {"Cancel", "Turn off"}, 1, false};

static void dialogs(void)
{
    /* Over a system screen everything is in the white layer. */
    gfx_surface_t s;
    settings(&s, 0, 0);
    gfx_rect(&s, 0, 0, GFX_W, GFX_H, (gfx_ink_t){UI_BACKGROUND, UI_DIM_ALPHA});
    ui_dialog(&s, &wifi_off);
    show("alert", (gfx_scene_t){0});

    /* Over an app the scene darkens it and cuts out the sheet. */
    static _Alignas(16) uint16_t app_pixels[GFX_W * GFX_ROWS];
    uint16_t light = gfx_rgb(0xf4, 0x8f, 0x80), dark = gfx_rgb(0xe8, 0x80, 0x72);
    for (int y = 0; y < GFX_ROWS; y++)
        for (int x = 0; x < GFX_W; x++)
            app_pixels[y * GFX_W + x] = (x / 12 + y / 12) & 1 ? light : dark;
    gfx_app_layer_t app = {.rgb565 = app_pixels};
    static const ui_dialog_t stopped = {
        "Snake stopped working", "Anything unsaved is lost.", {"Close", "Reopen"}, 1, false};
    gfx_round_t sheet = ui_dialog_sheet(&stopped);
    s = blank();
    ui_dialog(&s, &stopped);
    show("stopped", (gfx_scene_t){.app = &app, .dim = UI_DIM, .sheet = &sheet});

    static const ui_dialog_t wordy = {
        "A title far too long to fit even the widest sheet",
        "The body wraps onto a second line, then a third, and whatever is left after that "
        "ends with an ellipsis.",
        {"Keep the first", "Second"},
        0,
        false,
    };
    sheet = ui_dialog_sheet(&wordy);
    CHECK_EQ(sheet.w, GFX_FX(232));
    CHECK_EQ(sheet.h, GFX_FX(135));
    s = blank();
    ui_dialog(&s, &wordy);
    show("dialog-long", (gfx_scene_t){.app = &app, .dim = UI_DIM, .sheet = &sheet});
}

static void track(const char *name, ui_track_t t)
{
    gfx_surface_t s = blank();
    t.main = t.main ? t.main : "SumiOS";
    ui_track(&s, &t);
    show(name, (gfx_scene_t){0});
}

static void tracks(void)
{
    static const ui_track_row_t rows[] = {
        {"SumiOS", "running"}, {"Tools", "in memory"}, {"synth.bin", "1.4 MB"}, {"A name far too long for its row.bin", "2.1 MB"}};
    ui_track_list_t list = {plain, "Boot menu", rows, 4, 1, {0}};
    gfx_surface_t s = blank();
    ui_track_list(&s, &list);
    show("track-list", (gfx_scene_t){0});
    list.selected = 3;
    s = blank();
    ui_track_list(&s, &list);
    show("track-list-last", (gfx_scene_t){0});
    list = (ui_track_list_t){plain, "Boot menu", rows, 1, 0, {"Copy a .bin file", "to the firmware folder", "on the card"}};
    s = blank();
    ui_track_list(&s, &list);
    show("track-list-empty", (gfx_scene_t){0});

    s = blank();
    ui_track_warning(&s, &(ui_track_warning_t){"This is not an app",
                     "It takes over the whole device. It can read all of its memory, Wi-Fi passwords too.",
                     "Copy only what you trust.", {"Cancel", "Copy"}, 0});
    show("track-warning", (gfx_scene_t){0});
    s = blank();
    ui_boot(&s, UI_FRAC(0.92));
    ui_boot_key(&s, "Esc", "boot menu");
    show("boot-key-en", (gfx_scene_t){0});
    s = blank();
    ui_boot(&s, UI_FRAC(0.92));
    ui_boot_key(&s, "Esc", "wybór systemu");
    show("boot-key-pl", (gfx_scene_t){0});

    track("track-file", (ui_track_t){UI_TRACK_FILE, 0, NULL, "takes 2.3 MB", "Tools.bin",
          {"3 apps make room"}, {"Copy"}, 0});
    track("track-read", (ui_track_t){UI_TRACK_READ, UI_FRAC(0.62), NULL, NULL, "Checking 62%", {"One", "Two"}, {0}, 0});
    track("track-copy", (ui_track_t){UI_TRACK_COPY, UI_FRAC(0.46), NULL, NULL, "Copying 46%", {"One", "Two"}, {0}, 0});
    track("track-cut", (ui_track_t){UI_TRACK_CUT, UI_FRAC(0.3), NULL, NULL, "Cut off", {"One"}, {"Again"}, 0});
    track("track-ready", (ui_track_t){UI_TRACK_READY, 0, NULL, "Tools", "Ready", {"One"}, {"Start"}, 0});
    track("track-leave", (ui_track_t){UI_TRACK_LEAVE, 0, NULL, "Tools", "Starting", {"One", "Two"}, {0}, 0});
    track("track-aside", (ui_track_t){UI_TRACK_ASIDE, 0, "free track", "SumiOS", "Restart", {"One"}, {"Restart"}, 0});
    track("track-busy", (ui_track_t){UI_TRACK_BUSY, 0, "0.1.0-alpha.10", "Tools", "Occupied", {"One"}, {"Keep", "Remove"}, 1});
    track("track-back", (ui_track_t){UI_TRACK_BACK, 0, NULL, "A name far too long for a plate", "Back", {"One"}, {"Keep", "Remove"}, 0});
    track("track-gauge", (ui_track_t){UI_TRACK_GAUGE, 0, NULL, NULL, "Another chip", {"One", "Two"}, {0}, 0});
    track("track-long", (ui_track_t){UI_TRACK_LONG, 0, NULL, NULL, "Too long", {"One"}, {0}, 0});
    track("track-broken", (ui_track_t){UI_TRACK_BROKEN, 0, NULL, NULL, "Damaged", {"One"}, {0}, 0});
    track("track-locked", (ui_track_t){UI_TRACK_LOCKED, 0, NULL, NULL, "Encrypted", {"One"}, {0}, 0});

    /* The ends of the progress. Past them it stays as it is there. */
    static uint8_t last[sizeof layer];
    for (int show = UI_TRACK_READ; show <= UI_TRACK_COPY; show += UI_TRACK_COPY - UI_TRACK_READ)
        for (int i = -1; i <= 9; i++) {
            s = blank();
            ui_track(&s, &(ui_track_t){.show = (ui_track_show_t)show, .amount = i * UI_ONE / 8});
            CHECK_EQ(i > -1 && !memcmp(last, layer, sizeof last), i == 0 || i == 9);
            memcpy(last, layer, sizeof last);
        }
}

int main(void)
{
    boot();
    status();
    homes();
    launchers();
    searches();
    lists();
    dialogs();
    tracks();
    TEST_END();
}
