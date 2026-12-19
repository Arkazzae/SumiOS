/* Times the drawing code on the device. Every case runs once to fill the cache, then five more
 * times, and the fastest of the five is printed in processor cycles at 240 MHz. run.py reads the
 * lines that start with "bench:". */
#include <stdio.h>
#include <string.h>

#include "esp_cpu.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "dim.h"
#include "gfx/color.h"
#include "gfx/path.h"
#include "gfx/span.h"
#include "gfx/stream.h"
#include "gfx/text.h"
#include "transpose.h"
#include "ui/dialog.h"
#include "ui/home.h"
#include "ui/launcher.h"
#include "ui/list.h"
#include "ui/picture.h"
#include "ui/search.h"
#include "ui/strip.h"
#include "ui/volume.h"
#include "white.h"

void gfx_dim_c(uint16_t *pixels, unsigned groups, unsigned keep);
void gfx_transpose_c(const uint16_t *rows, int n, uint16_t *columns);
void gfx_white_c(const uint8_t *layer, int x, int n, uint16_t *columns);

enum { RUNS = 5, STACK = 12 * 1024 };

static _Alignas(16) uint16_t app[GFX_W * GFX_ROWS];
static _Alignas(16) uint16_t out[GFX_STREAM_COLUMNS * GFX_ROWS];
static _Alignas(16) uint16_t twin[GFX_STREAM_COLUMNS * GFX_ROWS];
static _Alignas(4) uint8_t white[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static _Alignas(4) uint8_t dense[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];
static uint16_t card[96 * 96];
static gfx_surface_t layer, colour;

static const char line28[] = "Sphinx of black quartz, judg";

static void report(const char *name, uint32_t cycles, int count, const char *unit)
{
    printf("bench: %-34s %8lu cycles %7.2f ms", name, (unsigned long)cycles, cycles / 240e3);
    if (count)
        printf(" %8.1f per %s", (double)cycles / count, unit);
    printf("\n");
}

/* `setup` runs before every run and is not timed. */
static void measure(const char *name, void (*setup)(void), void (*run)(void), int count,
                    const char *unit)
{
    uint32_t best = UINT32_MAX;
    for (int i = 0; i <= RUNS; i++) {
        if (setup)
            setup();
        uint32_t t = esp_cpu_get_cycle_count();
        run();
        t = esp_cpu_get_cycle_count() - t;
        if (i && t < best)
            best = t;
    }
    report(name, best, count, unit);
    vTaskDelay(1);
}

static void clear_layer(void)
{
    gfx_surface_init(&layer, white, GFX_W, GFX_H, GFX_WHITE4);
    memset(white, 0, sizeof white);
}

static void clear_colour(void)
{
    gfx_surface_init(&colour, app, GFX_W, GFX_H, GFX_RGB565);
    gfx_clear(&colour, gfx_rgb(0xff, 0x8a, 0x00));
}

static void filled_layer(void)
{
    clear_layer();
    gfx_rect(&layer, 0, 0, GFX_W, GFX_H, (gfx_ink_t){3, 255});
}

static void lines(gfx_surface_t *s, int count)
{
    gfx_style_t style = {&gfx_font_inter_15_500, GFX_LEFT, 0, {15, 255}};
    if (s->format == GFX_RGB565)
        style.ink.value = 0xffff;
    for (int i = 0; i < count; i++)
        gfx_text(s, 4, 16 + 18 * i, line28, 28, &style);
}

static void text_layer(void)
{
    lines(&layer, 7);
}

static void text_over(void)
{
    lines(&layer, 1);
}

static void text_colour(void)
{
    lines(&colour, 7);
}

static void clock62(void)
{
    gfx_style_t style = {&gfx_font_clock_62, GFX_CENTER, -32, {15, 255}};
    gfx_text(&layer, 120, 97, "14:05", 5, &style);
}

static void tile(void)
{
    gfx_round(&colour, &(gfx_round_t){GFX_FX(98), GFX_FX(40), GFX_FX(44), GFX_FX(44), GFX_FX(10.5)},
              (gfx_ink_t){0xffff, 255});
}

static void sheet(void)
{
    gfx_round(&layer, &(gfx_round_t){GFX_FX(20), GFX_FX(17), GFX_FX(200), GFX_FX(100), GFX_FX(18)},
              (gfx_ink_t){3, 255});
}

static const gfx_icon_t *const icons[] = {
    &gfx_icon_clock, &gfx_icon_weather,  &gfx_icon_files,
    &gfx_icon_music, &gfx_icon_settings, &gfx_icon_wifi,
};
static const gfx_icon_t *icon_now;

static void icon(void)
{
    gfx_icon(&layer, icon_now, GFX_FX(120), GFX_FX(60), GFX_FX(28), (gfx_ink_t){15, 255});
}

/* The middle tile and its icon in the moving launcher below, and the same tile at rest. */
static void tile_moving(void)
{
    gfx_fx_t z = GFX_FX(65.4);
    gfx_round(&layer, &(gfx_round_t){GFX_FX(99.3) - z / 2, GFX_FX(62) - z / 2, z, z, z * 6 / 25},
              (gfx_ink_t){11, 255});
}

static void tile_still(void)
{
    gfx_round(&layer, &(gfx_round_t){GFX_FX(84), GFX_FX(26), GFX_FX(72), GFX_FX(72), GFX_FX(17.28)},
              (gfx_ink_t){15, 255});
}

static void icon_moving(void)
{
    gfx_icon(&layer, &gfx_icon_clock, GFX_FX(99.3), GFX_FX(62), GFX_FX(37.9), (gfx_ink_t){3, 255});
}

static void arc(void)
{
    gfx_arc(&layer, GFX_FX(120), GFX_FX(67), GFX_FX(40), GFX_FX(6), 0, 65536 * 3 / 4,
            (gfx_ink_t){15, 255});
}

static const ui_status_t bar = {"14:05", 3, 78};
/* The tiles around the fourth app of a row, 0.3 of the way to the fifth. */
static const ui_app_t apps[UI_LAUNCHER_TILES] = {
    {"Clock", &gfx_icon_clock},           {"Weather", &gfx_icon_weather},
    {"Files", &gfx_icon_files},           {"Music", &gfx_icon_music},
    {"Notes", &gfx_icon_notes},           {"Snake", &gfx_icon_snake},
    {"Calculator", &gfx_icon_calculator}, {"Terminal", &gfx_icon_terminal},
};

static void home(void)
{
    clear_layer();
    ui_home(&layer, &(ui_home_t){.status = {"Thu 17 Dec", 3, 78},
                                 .time = "14:05",
                                 .date = "Thursday, 17 December"});
}

static void launcher(void)
{
    clear_layer();
    ui_launcher_t row = {bar, .frac = UI_FRAC(0.3)};
    memcpy(row.tiles, apps, sizeof apps);
    ui_launcher(&layer, &row);
}

static void launcher_still(void)
{
    clear_layer();
    ui_launcher_t row = {bar, .frac = 0};
    memcpy(row.tiles, apps, sizeof apps);
    ui_launcher(&layer, &row);
}

static void search(void)
{
    static const ui_result_t found[] = {
        {&gfx_icon_music, "Music", "App"},
        {&gfx_icon_mute, "Mute", "Setting"},
        {&gfx_icon_notes, "Museum", "Note"},
    };
    clear_layer();
    ui_search(&layer, &(ui_search_t){"mu", "sic", NULL, found, 3, 0});
}

static const ui_row_t rows[] = {
    {&gfx_icon_wifi, "Wi-Fi", "Home", UI_NO_SWITCH, 0, false},
    {&gfx_icon_bluetooth, "Bluetooth", "Off", UI_NO_SWITCH, 0, false},
    {&gfx_icon_moon, "Display", "70%", UI_NO_SWITCH, 0, false},
    {&gfx_icon_sound, "Sound", "62", UI_NO_SWITCH, 0, false},
    {&gfx_icon_lock, "Lock with a code", NULL, UI_SWITCH_ON, 0, false},
};

static void settings(void)
{
    clear_layer();
    ui_list(&layer, &(ui_list_t){{NULL, 3, 78}, "Settings", rows, 5, 0, 0});
}

static const ui_dialog_t question = {
    "Turn off Wi-Fi?", "Weather won\xe2\x80\x99t update.", {"Cancel", "Turn off"}, 1, false};

static void dialog(void)
{
    settings();
    gfx_rect(&layer, 0, 0, GFX_W, GFX_H, (gfx_ink_t){UI_BACKGROUND, UI_DIM_ALPHA});
    ui_dialog(&layer, &question);
}

static void stopped(void)
{
    clear_layer();
    ui_dialog(&layer, &question);
}

/* The timer card of the design pictures. */
static void card_picture(void)
{
    gfx_surface_t s;
    gfx_surface_init(&s, card, 96, 96, GFX_RGB565);
    gfx_clear(&s, gfx_rgb(0xff, 0x8a, 0x00));
    gfx_arc(&s, GFX_FX(48), GFX_FX(48), GFX_FX(34), GFX_FX(9), 0, 65536,
            (gfx_ink_t){gfx_rgb(0xb8, 0x56, 0), 255});
    gfx_arc(&s, GFX_FX(48), GFX_FX(48), GFX_FX(34), GFX_FX(9), 0, 65536 * 272 / 600,
            (gfx_ink_t){0xffff, 255});
    gfx_style_t st = {&gfx_font_inter_19_700, GFX_CENTER, 0, {gfx_rgb(0x1a, 0x0b, 0), 255}};
    gfx_text(&s, 48, 55, "4:32", 4, &st);
}

static const gfx_backdrop_t timer_backdrop = {{
    {{122, 56, 6}, {108, 55, 5}, {101, 56, 5}, {108, 65, 5}, {111, 72, 6}},
    {{102, 47, 5}, {91, 46, 5}, {83, 46, 4}, {87, 53, 4}, {93, 60, 5}},
    {{66, 30, 3}, {58, 30, 3}, {53, 30, 3}, {56, 34, 3}, {59, 39, 3}},
}};

static const ui_card_t timer = {.picture = {card, 96, 96, 96},
                                .backdrop = &timer_backdrop,
                                .title = "Pasta",
                                .line = "Timer",
                                .progress = UI_FRAC(272.0 / 600)};

static void home_card(void)
{
    clear_layer();
    ui_home(
        &layer,
        &(ui_home_t){
            .status = bar, .time = "14:05", .date = "Thursday", .card = &timer, .live = UI_ONE});
}

/* The timer in the strip over an app. */
static uint16_t thumb[UI_THUMB * UI_THUMB];
static gfx_round_t strip_sheet;
static gfx_picture_t strip_picture;
static const ui_strip_t over_app = {
    {thumb, UI_THUMB, UI_THUMB, UI_THUMB}, false, "Pasta", "Until 14:09", NULL, UI_ONE};

static void strip(void)
{
    clear_layer();
    ui_thumb(&(gfx_image_t){card, 96, 96, 96}, thumb);
    ui_strip(&layer, &over_app);
}

static gfx_scene_t scene;
static gfx_round_t sheet_now;

/* The spans the streamer asks for under a sheet, one for each column. */
static void sheet_spans(void)
{
    gfx_round_t turned = {sheet_now.y, sheet_now.x, sheet_now.h, sheet_now.w, sheet_now.radius};
    gfx_span_t s;
    for (int x = 0; x < GFX_W; x++)
        gfx_round_span(&turned, x, &s);
}

static void frame(void)
{
    for (int x = 0; x < GFX_W; x += GFX_STREAM_COLUMNS)
        gfx_stream(&scene, x, GFX_STREAM_COLUMNS, out);
}

/* An app layer with something in every pixel, and a white layer that is mostly 15, as under a
 * full-screen system sheet. */
static void layers(void)
{
    for (int i = 0; i < GFX_W * GFX_ROWS; i++)
        app[i] = (uint16_t)(i * 2654435761u >> 16);
    gfx_surface_t s;
    gfx_surface_init(&s, dense, GFX_W, GFX_H, GFX_WHITE4);
    gfx_clear(&s, 15);
    gfx_style_t style = {&gfx_font_inter_15_500, GFX_LEFT, 0, {0, 255}};
    for (int i = 0; i < 6; i++)
        gfx_text(&s, 10, 20 + 20 * i, line28, 28, &style);
    gfx_round(&s, &(gfx_round_t){GFX_FX(160), GFX_FX(20), GFX_FX(60), GFX_FX(90), GFX_FX(12)},
              (gfx_ink_t){6, 255});
}

/* Every colour at every weight. Spare pixels at either end must stay as they were. */
static void dimming(void)
{
    enum { PIXELS = 2048 };
    _Static_assert(PIXELS + 16 <= sizeof out / sizeof *out, "room for the guards");
    int bad = 0;
    for (unsigned keep = 0; keep <= 64; keep++) {
        for (unsigned base = 0; base < 65536; base += PIXELS) {
            for (unsigned i = 0; i < sizeof out / sizeof *out; i++)
                out[i] = (uint16_t)(base + i - 8);
            memcpy(twin, out, sizeof out);
            gfx_dim(out + 8, PIXELS / 16, keep);
            gfx_dim_c(twin + 8, PIXELS / 16, keep);
            bad += memcmp(out, twin, sizeof out) != 0;
        }
    }
    printf("bench: %-34s %s\n", "dim, assembly against C", bad ? "FAIL" : "same");
}

static void transposes(void)
{
    int bad = 0;
    for (int x = 0; x < GFX_W; x += 8) {
        for (int n = 8; n <= GFX_STREAM_COLUMNS && x + n <= GFX_W; n += 8) {
            memset(out, 0xa5, sizeof out);
            memset(twin, 0xa5, sizeof twin);
            gfx_transpose(app + x, n, out);
            gfx_transpose_c(app + x, n, twin);
            bad += memcmp(out, twin, sizeof out) != 0;
        }
    }
    printf("bench: %-34s %s\n", "transpose, assembly against C", bad ? "FAIL" : "same");
}

/* The white layer as it is now over every place of the app, then over black. */
static int white_places(void)
{
    int bad = 0;
    for (int black = 0; black < 2; black++) {
        for (int x = 0; x < GFX_W; x += 8) {
            for (int n = 8; n <= GFX_STREAM_COLUMNS && x + n <= GFX_W; n += 8) {
                gfx_transpose(app + x, n, out);
                if (black)
                    memset(out, 0, n / 2 * GFX_ROWS * sizeof *out);
                memcpy(twin, out, sizeof out);
                gfx_white(white, x, n, out);
                gfx_white_c(white, x, n, twin);
                bad += memcmp(out, twin, sizeof out) != 0;
            }
        }
    }
    return bad;
}

static void whites(void)
{
    static void (*const screens[])(void) = {settings, dialog, stopped, strip, home, launcher};
    int bad = 0;
    memcpy(white, dense, sizeof white);
    bad += white_places();
    for (size_t i = 0; i < sizeof screens / sizeof *screens; i++) {
        screens[i]();
        bad += white_places();
    }
    /* Random layers, from full to mostly empty words. */
    uint32_t state = 1;
    for (int k = 0; k < 16; k++) {
        for (size_t i = 0; i < sizeof white; i += 4) {
            state = state * 1664525u + 1013904223u;
            uint32_t kind = state >> 29, v = kind < (unsigned)k % 8 ? 0 : kind == 7 ? ~0u : state;
            memcpy(white + i, &v, 4);
        }
        bad += white_places();
    }
    printf("bench: %-34s %s\n", "white over colour, assembly against C", bad ? "FAIL" : "same");
}

static void bench(void *unused)
{
    (void)unused;
    card_picture();
    layers();
    dimming();
    transposes();
    whites();

    measure("text, empty white layer", clear_layer, text_layer, 7 * 28, "glyph");
    measure("text, over drawn white layer", filled_layer, text_over, 28, "glyph");
    measure("text, RGB565", clear_colour, text_colour, 7 * 28, "glyph");
    measure("clock, 62 px", clear_layer, clock62, 5, "glyph");
    measure("tile 44 x 44, RGB565", clear_colour, tile, 0, NULL);
    measure("sheet 200 x 100, white layer", clear_layer, sheet, 0, NULL);
    for (size_t i = 0; i < sizeof icons / sizeof *icons; i++) {
        icon_now = icons[i];
        measure("icon, 28 px", clear_layer, icon, 0, NULL);
    }
    measure("tile 65 px, moving, white layer", clear_layer, tile_moving, 0, NULL);
    measure("tile 72 px, still, white layer", clear_layer, tile_still, 0, NULL);
    measure("icon, 38 px, moving", clear_layer, icon_moving, 0, NULL);
    measure("arc, radius 40, width 6", clear_layer, arc, 0, NULL);

    measure("screen: home", NULL, home, 0, NULL);
    measure("screen: home with a card", NULL, home_card, 0, NULL);
    measure("screen: launcher, moving", NULL, launcher, 0, NULL);
    measure("screen: launcher, still", NULL, launcher_still, 0, NULL);
    measure("screen: search", NULL, search, 0, NULL);
    measure("screen: settings", NULL, settings, 0, NULL);
    measure("screen: dialog", NULL, dialog, 0, NULL);
    measure("screen: strip", NULL, strip, 0, NULL);
    measure("picture: timer card", NULL, card_picture, 0, NULL);

    enum { PIXELS = GFX_W * GFX_H };
    gfx_app_layer_t rgb = {.rgb565 = app};
    ui_home_layers_t layers;
    gfx_round_t cut = ui_dialog_sheet(&question);
    sheet_now = cut;
    measure("spans: dialog sheet, every column", NULL, sheet_spans, GFX_W, "column");
    scene = (gfx_scene_t){.app = &rgb};
    measure("stream: app", NULL, frame, PIXELS, "px");
    scene.white = dense;
    measure("stream: app, mostly white layer", NULL, frame, PIXELS, "px");
    stopped();
    scene.white = white;
    measure("stream: app, dialog", NULL, frame, PIXELS, "px");
    scene = (gfx_scene_t){.app = &rgb, .dim = UI_DIM, .sheet = &cut, .white = white};
    measure("stream: app, dim, sheet, dialog", NULL, frame, PIXELS, "px");
    strip();
    scene = (gfx_scene_t){.app = &rgb, .white = white};
    ui_strip_scene(&over_app, &strip_sheet, &strip_picture, &scene);
    measure("stream: app with the strip", NULL, frame, PIXELS, "px");
    clear_layer();
    ui_volume(&layer, 62);
    cut = ui_volume_sheet();
    sheet_now = cut;
    measure("spans: volume sheet, every column", NULL, sheet_spans, GFX_W, "column");
    scene = (gfx_scene_t){.app = &rgb, .sheet = &cut, .white = white};
    measure("stream: app with the volume bar", NULL, frame, PIXELS, "px");
    settings();
    scene = (gfx_scene_t){.white = white};
    measure("stream: settings over black", NULL, frame, PIXELS, "px");
    scene = (gfx_scene_t){.backdrop = &timer_backdrop};
    measure("stream: backdrop", NULL, frame, PIXELS, "px");
    home_card();
    scene = (gfx_scene_t){.white = white};
    ui_home_scene(
        &(ui_home_t){
            .status = bar, .time = "14:05", .card = &timer, .next = &timer, .live = UI_ONE},
        &layers, &scene);
    measure("stream: home, two cards", NULL, frame, PIXELS, "px");

    printf("bench: done\n");
    vTaskDelete(NULL);
}

void app_main(void)
{
    /* A program that fails at once would leave no time to replace it. */
    vTaskDelay(pdMS_TO_TICKS(2000));
    xTaskCreatePinnedToCore(bench, "bench", STACK, NULL, 5, NULL, 1);
}
