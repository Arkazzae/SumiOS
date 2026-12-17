/* Every system screen, sent through gfx_stream and compared with its approved picture in
 * tests/screens. A missing or different picture is written to build/screens. If the change is
 * intended, copy it over the approved one. */
#define _POSIX_C_SOURCE 200809L

#include <string.h>
#include <sys/stat.h>

#include "common/png.h"
#include "gfx/stream.h"
#include "test.h"
#include "gfx/color.h"
#include "gfx/path.h"
#include "gfx/shape.h"
#include "ui/boot.h"
#include "ui/dialog.h"
#include "ui/home.h"
#include "ui/launcher.h"
#include "ui/list.h"
#include "ui/search.h"

static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static _Alignas(16) uint16_t frame[GFX_W * GFX_ROWS];

static gfx_surface_t blank(void)
{
    gfx_surface_t s;
    memset(layer, 0, sizeof layer);
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    return s;
}

/* A channel of `bits` to 8 bits, rounded. */
static uint8_t widen(unsigned v, unsigned bits)
{
    unsigned top = (1u << bits) - 1;
    return (uint8_t)((v * 510 + top) / (2 * top));
}

static bool same_file(const char *path, const uint8_t *data, size_t size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    static uint8_t old[1 << 17];
    size_t n = fread(old, 1, sizeof old, f);
    fclose(f);
    return n == size && !memcmp(old, data, size);
}

static void approve(const char *name, gfx_scene_t scene)
{
    static uint8_t rgb[GFX_W * GFX_H * 3];
    scene.white = layer;
    for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS)
        gfx_stream(&scene, x, GFX_STREAM_COLUMNS, frame + x * GFX_ROWS);
    for (int y = 0; y < GFX_H; y++) {
        for (int x = 0; x < GFX_W; x++) {
            uint16_t p = frame[x * GFX_ROWS + y];
            uint8_t *o = rgb + (y * GFX_W + x) * 3;
            o[0] = widen(p >> 11, 5);
            o[1] = widen(p >> 5 & 63, 6);
            o[2] = widen(p & 31, 5);
        }
    }
    size_t size;
    uint8_t *png = png_encode(rgb, GFX_W, GFX_H, &size);
    char path[64];
    snprintf(path, sizeof path, "tests/screens/%s.png", name);
    if (!same_file(path, png, size)) {
        mkdir("build", 0777);
        mkdir("build/screens", 0777);
        snprintf(path, sizeof path, "build/screens/%s.png", name);
        FILE *f = fopen(path, "wb");
        CHECK(f && fwrite(png, 1, size, f) == size);
        if (f)
            fclose(f);
        printf("%s differs from the approved picture, see %s\n", name, path);
        test_failures++;
    }
    free(png);
}

static const ui_status_t bar = {"14:05", 3, 78}, plain = {NULL, 3, 78};

static void boot(void)
{
    gfx_surface_t s = blank();
    ui_boot(&s, UI_FRAC(0.45));
    approve("boot", (gfx_scene_t){0});
    s = blank();
    ui_boot(&s, 0);
    approve("boot-start", (gfx_scene_t){0});
}

static void status(void)
{
    static const struct {
        const char *name;
        ui_status_t status;
    } cases[] = {
        {"status-weak", {"Thu 17 Dec", 1, 0}},
        {"status-fair", {"A very long line of text that has to end before the icons", 2, 100}},
        {"status-offline", {NULL, 0, 150}},
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        gfx_surface_t s = blank();
        ui_status(&s, &cases[i].status);
        approve(cases[i].name, (gfx_scene_t){0});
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
    gfx_picture_t pictures[2];
    gfx_scene_t scene = {0};
    gfx_surface_t s = blank();
    ui_home(&s, h);
    ui_home_scene(h, pictures, &scene);
    approve(name, scene);
}

static void homes(void)
{
    ui_card_t timer = {timer_picture(), &timer_backdrop, "Pasta", "Timer", UI_FRAC(272.0 / 600)};
    ui_card_t black = {timer.picture, NULL, "A title much too long for the card",
                       "Second line, also long", -1};
    ui_home_t h = {{"Thu 17 Dec", 3, 78}, "14:05", "Thursday, 17 December", NULL, NULL, NULL, 0};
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
    h = (ui_home_t){{"Thu 17 Dec", 2, 40}, "9:41", "Thursday, 17 December", "Ignored", &black, NULL,
                    UI_ONE};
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

static void launcher(const char *name, const ui_app_t *list, int count, ui_frac_t position)
{
    gfx_surface_t s = blank();
    ui_launcher(&s, &(ui_launcher_t){bar, list, count, position});
    if (name)
        approve(name, (gfx_scene_t){0});
}

static void launchers(void)
{
    launcher("launcher", apps, 12, UI_FRAC(3));
    launcher("launcher-between", apps, 12, UI_FRAC(3.3));
    launcher("launcher-one", apps, 1, UI_FRAC(-0.25));
    launcher("launcher-none", apps, 0, UI_FRAC(5));
    /* The row wraps: a whole turn, or any number of them, gives the same picture. */
    static const ui_frac_t same[] = {UI_FRAC(3.3) + 12 * UI_ONE, UI_FRAC(3.3) - 24 * UI_ONE,
                                     UI_FRAC(3.3) + 12 * 2000 * UI_ONE};
    for (size_t i = 0; i < sizeof same / sizeof *same; i++) {
        launcher(NULL, apps, 12, same[i]);
        approve("launcher-between", (gfx_scene_t){0});
    }
    launcher(NULL, apps, 12, INT32_MIN);
    launcher(NULL, apps, 12, INT32_MAX);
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
    approve("search", (gfx_scene_t){0});
    s = blank();
    ui_search(&s, &(ui_search_t){"mussic", NULL, "No results. Did you mean:", found, 1, 0});
    approve("search-none", (gfx_scene_t){0});
    s = blank();
    ui_search(&s, &(ui_search_t){"", NULL, NULL, NULL, 0, 0});
    approve("search-empty", (gfx_scene_t){0});
}

static const ui_row_t settings_rows[] = {
    {&gfx_icon_wifi, "Wi-Fi", "Home", UI_NO_SWITCH},
    {&gfx_icon_bluetooth, "Bluetooth", "Off", UI_NO_SWITCH},
    {&gfx_icon_moon, "Display", "70%", UI_NO_SWITCH},
    {&gfx_icon_sound, "Sound", "62", UI_NO_SWITCH},
    {&gfx_icon_lock, "Lock with a code after the screen turns off", NULL, UI_SWITCH_ON},
    {&gfx_icon_mute, "Silent", NULL, UI_SWITCH_OFF},
    {NULL, "Without an icon", "A long value that is cut", UI_NO_SWITCH},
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
    approve("settings", (gfx_scene_t){0});
    settings(&s, 4, UI_FRAC(2.6));
    approve("settings-scrolled", (gfx_scene_t){0});
    settings(&s, 5, UI_FRAC(3));
    approve("settings-switch", (gfx_scene_t){0});

    /* Rows stay inside a clip the caller set, which comes back afterwards. */
    gfx_rect_t half = {0, 0, GFX_W, 80};
    s = blank();
    gfx_surface_clip(&s, &half);
    ui_list(&s, &(ui_list_t){plain, "Settings", settings_rows, 7, 1, UI_FRAC(-0.5)});
    CHECK(!memcmp(&s.clip, &half, sizeof half));
    approve("settings-clipped", (gfx_scene_t){0});
}

static const ui_dialog_t wifi_off = {
    "Turn off Wi-Fi?", "Weather won\xe2\x80\x99t update.", {"Cancel", "Turn off"}, 1};

static void dialogs(void)
{
    /* Over a system screen everything is in the white layer. */
    gfx_surface_t s;
    settings(&s, 0, 0);
    gfx_rect(&s, 0, 0, GFX_W, GFX_H, (gfx_ink_t){UI_BACKGROUND, UI_DIM_ALPHA});
    ui_dialog(&s, &wifi_off);
    approve("alert", (gfx_scene_t){0});

    /* Over an app the scene darkens it and cuts out the sheet. */
    static _Alignas(16) uint16_t app_pixels[GFX_W * GFX_ROWS];
    uint16_t light = gfx_rgb(0xf4, 0x8f, 0x80), dark = gfx_rgb(0xe8, 0x80, 0x72);
    for (int y = 0; y < GFX_ROWS; y++)
        for (int x = 0; x < GFX_W; x++)
            app_pixels[y * GFX_W + x] = (x / 12 + y / 12) & 1 ? light : dark;
    gfx_app_layer_t app = {.rgb565 = app_pixels};
    static const ui_dialog_t stopped = {
        "Snake stopped working", "Anything unsaved is lost.", {"Close", "Reopen"}, 1};
    gfx_round_t sheet = ui_dialog_sheet(&stopped);
    s = blank();
    ui_dialog(&s, &stopped);
    approve("stopped", (gfx_scene_t){.app = &app, .dim = UI_DIM, .sheet = &sheet});

    static const ui_dialog_t wordy = {
        "A title far too long to fit even the widest sheet",
        "The body wraps onto a second line, then a third, and whatever is left after that "
        "ends with an ellipsis.",
        {"Keep the first", "Second"},
        0,
    };
    sheet = ui_dialog_sheet(&wordy);
    CHECK_EQ(sheet.w, GFX_FX(232));
    CHECK_EQ(sheet.h, GFX_FX(135));
    s = blank();
    ui_dialog(&s, &wordy);
    approve("dialog-long", (gfx_scene_t){.app = &app, .dim = UI_DIM, .sheet = &sheet});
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
    TEST_END();
}
