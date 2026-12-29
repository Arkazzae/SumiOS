/* Home in all its states against approved pictures, and a sweep over the day that every look keeps
 * its texts apart. If a change is intended, copy the new picture from build/pictures over the old
 * one. */
#include <string.h>

#include "../components/shell/src/words.h"
#include "gfx/assets.h"
#include "gfx/color.h"
#include "gfx/palette.h"
#include "screen.h"
#include "ui/home.h"
#include "ui/picture.h"
#include "ui/strip.h"
#include "ui/volume.h"

static uint8_t layer[GFX_STRIDE_WHITE4(GFX_W) * GFX_H];

static gfx_surface_t blank(void)
{
    gfx_surface_t s;
    memset(layer, 0, sizeof layer);
    gfx_surface_init(&s, layer, GFX_W, GFX_H, GFX_WHITE4);
    return s;
}

/* Covers drawn here: a soft gradient with a round sun and a band, in three moods. */
static uint16_t sea_pixels[96 * 96], night_pixels[96 * 96], sand_pixels[96 * 96];

static gfx_image_t cover(uint16_t *px, const uint8_t from[3], const uint8_t to[3],
                         const uint8_t sun[3])
{
    for (int y = 0; y < 96; y++) {
        for (int x = 0; x < 96; x++) {
            int t = (x + 2 * y) * 255 / 285, dx = x - 62, dy = y - 34;
            uint8_t c[3];
            for (int i = 0; i < 3; i++)
                c[i] = (uint8_t)((from[i] * (255 - t) + to[i] * t) / 255);
            if (dx * dx + dy * dy < 18 * 18)
                memcpy(c, sun, 3);
            else if (y > 66 && y < 74)
                for (int i = 0; i < 3; i++)
                    c[i] = (uint8_t)(c[i] * 3 / 5);
            px[y * 96 + x] = gfx_rgb(c[0], c[1], c[2]);
        }
    }
    return (gfx_image_t){px, 96, 96, 96};
}

static uint16_t timer_pixels[96 * 96], done_pixels[96 * 96], rec_pixels[96 * 96],
    list_pixels[96 * 96];

static gfx_image_t picture(uint16_t *px)
{
    return (gfx_image_t){px, 96, 96, 96};
}

static void system_pictures(void)
{
    static const uint8_t levels[UI_LEVELS] = {204, 115, 64,  153, 51,  128, 191,
                                              102, 230, 153, 77,  179, 255};
    gfx_surface_t s;
    gfx_surface_init(&s, timer_pixels, 96, 96, GFX_RGB565);
    ui_picture_timer(&s, 272, 600, false);
    gfx_surface_init(&s, done_pixels, 96, 96, GFX_RGB565);
    ui_picture_timer(&s, 0, 600, false);
    gfx_surface_init(&s, rec_pixels, 96, 96, GFX_RGB565);
    ui_picture_recording(&s, 84, levels);
    gfx_surface_init(&s, list_pixels, 96, 96, GFX_RGB565);
    ui_picture_list(&s, 3, "left");
}

/* The four system pictures and their thumbnails side by side on black. */
static void show_pictures(void)
{
    static _Alignas(16) uint16_t app[GFX_W * GFX_ROWS];
    static uint16_t thumbs[4][UI_THUMB * UI_THUMB];
    uint16_t *all[4] = {timer_pixels, done_pixels, rec_pixels, list_pixels};
    gfx_surface_t s;
    gfx_surface_init(&s, app, GFX_W, GFX_ROWS, GFX_RGB565);
    gfx_clear(&s, 0);
    for (int i = 0; i < 4; i++) {
        gfx_image_t big = {all[i], 48, 96, 96}, thumb = {thumbs[i], UI_THUMB, UI_THUMB, UI_THUMB};
        ui_thumb(&(gfx_image_t){all[i], 96, 96, 96}, thumbs[i]);
        big.pixels = all[i] + 24; /* The middle half, so that four fit. */
        gfx_image(&s, &big, 4 + 59 * i, 2, 0);
        gfx_image(&s, &thumb, 11 + 59 * i, 99, 0);
    }
    gfx_app_layer_t a = {.rgb565 = app};
    blank();
    approve("home-pictures", &(gfx_scene_t){.app = &a, .white = layer});
}

static const ui_status_t bar = {"Thu 17 Dec", 3, 78, false, false, false};

static void show(const char *name, const ui_home_t *h, int volume)
{
    ui_home_layers_t layers;
    gfx_scene_t scene = {0};
    gfx_surface_t s = blank();
    gfx_round_t sheet = ui_volume_sheet();
    ui_home(&s, h);
    ui_home_scene(h, &layers, &scene);
    if (volume >= 0) {
        ui_volume(&s, (unsigned)volume);
        scene.sheet = &sheet;
    }
    scene.white = layer;
    approve(name, &scene);
}

static const ui_city_t cities[] = {{"Tokyo", 22, 5}, {"London", 13, 5}, {"New York", 8, 5}};

static ui_face_t face(ui_look_t look)
{
    return (ui_face_t){.look = look,
                       .hour = 14,
                       .minute = 5,
                       .day = "Thursday",
                       .day_month = "17 December",
                       .letters = {"M", "T", "W", "T", "F", "S", "S"},
                       .dates = {14, 15, 16, 17, 18, 19, 20},
                       .today = 3,
                       .rest = 0x60,
                       .here = "Warsaw",
                       .cities = cities,
                       .words = {"five past two"}};
}

static void looks(void)
{
    static const char *const names[] = {"classic", "big",   "day",  "week",
                                        "cities",  "hands", "words"};
    for (int i = 0; i < 7; i++) {
        ui_face_t f = face((ui_look_t)i);
        ui_home_t h = {.status = bar, .time = "14:05", .date = "Thursday, 17 December", .face = &f};
        char name[40];
        snprintf(name, sizeof name, "home-%s", names[i]);
        show(name, &h, -1);
        h.notice = "Alarm at 7:00";
        snprintf(name, sizeof name, "home-%s-notice", names[i]);
        show(name, &h, -1);
    }
    /* Three lines of words put the notice in the status bar. */
    ui_face_t f = face(UI_WORDS);
    f.hour = 7;
    f.minute = 35;
    f.words[0] = "twenty-five to";
    f.words[1] = "eight o'clock";
    f.words[2] = "in the morning";
    ui_home_t h = {.status = bar,
                   .time = "7:35",
                   .date = "Thursday, 17 December",
                   .face = &f,
                   .notice = "Battery low, 10%"};
    show("home-words-three", &h, -1);
    h.status.portal = true; /* Its sign keeps its place beside a long one. */
    h.notice = "Dentist, Marszałkowska 21 at 8:15";
    show("home-notice-portal", &h, -1);
    f = face(UI_HANDS);
    f.hour = 21;
    f.minute = 48;
    f.day = "Wednesday";
    h = (ui_home_t){.status = bar,
                    .time = "21:48",
                    .date = "",
                    .face = &f,
                    .notice = "A notice long enough for two lines"};
    show("home-hands-late", &h, -1);
}

static void cards(void)
{
    static const uint8_t sea[3][3] = {{10, 70, 120}, {0, 170, 160}, {255, 220, 120}};
    static const uint8_t night[3][3] = {{40, 10, 70}, {200, 40, 120}, {255, 240, 250}};
    static const uint8_t sand[3][3] = {{230, 180, 110}, {150, 80, 40}, {250, 250, 240}};
    static gfx_backdrop_t sea_back, night_back, sand_back, timer_back, rec_back, list_back;
    gfx_image_t a = cover(sea_pixels, sea[0], sea[1], sea[2]);
    gfx_image_t b = cover(night_pixels, night[0], night[1], night[2]);
    gfx_image_t c = cover(sand_pixels, sand[0], sand[1], sand[2]);
    gfx_palette(&a, &sea_back);
    gfx_palette(&b, &night_back);
    gfx_palette(&c, &sand_back);
    gfx_palette_colour(UI_TIMER_COLOUR, &timer_back);
    gfx_palette_colour(UI_RECORDING_COLOUR, &rec_back);
    gfx_palette_colour(UI_LIST_COLOUR, &list_back);

    ui_card_t radio = {a, &sea_back, "Radio Wave", "The Bay", -1, false, NULL};
    ui_card_t paused = radio, lost = radio,
              music = {b, &night_back, "Low Tide", "Nora Vale", UI_FRAC(134.0 / 346), false, NULL};
    paused.line = "Stopped";
    paused.paused = true;
    paused.mark = &gfx_icon_play;
    lost.line = "Connecting…";
    lost.paused = true;
    lost.mark = &gfx_icon_wifi;
    ui_card_t vinyl = {c, &sand_back, "Vinyl", "Side B", -1, false, NULL};
    ui_card_t timer = {picture(timer_pixels), &timer_back, "Pasta", "Until 14:09", -1, false, NULL};
    ui_card_t done = {picture(done_pixels), &timer_back, "Time is up", "Pasta", -1, false, NULL};
    ui_card_t rec = {picture(rec_pixels), &rec_back, "Recording", "Talk 3", -1, false, NULL};
    ui_card_t list = {
        picture(list_pixels), &list_back, "Shopping", "Milk, Coffee", -1, false, NULL};

    ui_home_t h = {.status = bar, .time = "14:05", .live = UI_ONE, .card = &radio};
    show("home-live", &h, -1);
    h.card = &paused;
    show("home-paused", &h, -1);
    h.card = &lost;
    show("home-lost", &h, -1);
    h.card = &music;
    show("home-music", &h, -1);
    h.card = &radio;
    h.next = &timer;
    show("home-two", &h, -1);
    h.next = NULL;
    show("home-volume", &h, 62);
    show("home-volume-mute", &h, 0);

    /* Switching: the card that comes slides in from the right while the colours blend. */
    h = (ui_home_t){.status = bar,
                    .time = "14:05",
                    .live = UI_ONE,
                    .card = &vinyl,
                    .from = &radio,
                    .next = &timer,
                    .switched = UI_ONE / 4};
    show("home-switch", &h, -1);
    h.switched = UI_ONE / 2;
    h.card = &paused;
    show("home-switch-paused", &h, -1);
    h = (ui_home_t){.status = bar,
                    .time = "14:05",
                    .live = UI_ONE,
                    .card = &radio,
                    .from = &vinyl,
                    .next = &vinyl,
                    .switched = UI_ONE / 3,
                    .back = true};
    show("home-switch-back", &h, -1);

    ui_controls_t media = {.kind = UI_CONTROL_KEYS,
                           .sides = {{&gfx_icon_previous, NULL}, {&gfx_icon_next, NULL}},
                           .playing = true,
                           .progress = -1,
                           .caption = "1 of 5"};
    ui_controls_t song = media, minutes = {.kind = UI_CONTROL_KEYS,
                                           .sides = {{NULL, "−1"}, {NULL, "+1"}},
                                           .progress = -1,
                                           .pressed = 1,
                                           .caption = "min"};
    song.caption = NULL;
    song.progress = UI_FRAC(134.0 / 346);
    song.playing = false;
    song.pressed = -1;
    ui_controls_t off = {.kind = UI_CONTROL_BUTTON, .button = "Dismiss", .progress = -1};
    ui_controls_t stop = {.kind = UI_CONTROL_STOP, .button = "Stop", .progress = -1};
    static const ui_tick_t items[] = {{"Bread", true},
                                      {"Milk", false},
                                      {"Coffee", false},
                                      {"A very long name of apples", true},
                                      {"Batteries", false}};
    ui_controls_t ticks = {
        .kind = UI_CONTROL_TICKS, .ticks = items, .count = 5, .selected = 3, .progress = -1};
    ui_status_t icons = {NULL, 3, 78, false, false, false};
    h = (ui_home_t){
        .status = icons, .time = "14:05", .live = UI_ONE, .card = &radio, .controls = &media};
    show("home-keys", &h, -1);
    h.card = &music;
    h.controls = &song;
    show("home-keys-bar", &h, -1);
    h.card = &timer;
    h.controls = &minutes;
    show("home-keys-text", &h, -1);
    h.card = &done;
    h.controls = &off;
    show("home-button", &h, -1);
    h.card = &rec;
    h.controls = &stop;
    show("home-stop", &h, -1);
    h.card = &list;
    h.controls = &ticks;
    h.next = &radio;
    show("home-ticks", &h, -1);
}

/* The strip over an app, half way down and in place. */
static void strips(void)
{
    static _Alignas(16) uint16_t app[GFX_W * GFX_ROWS];
    static uint16_t thumb[UI_THUMB * UI_THUMB], small[UI_THUMB * UI_THUMB];
    for (int i = 0; i < GFX_W * GFX_ROWS; i++)
        app[i] = gfx_rgb((uint8_t)(i % GFX_W), 200, (uint8_t)(i / GFX_W * 255 / GFX_ROWS));
    gfx_image_t sea = {sea_pixels, 96, 96, 96};
    ui_thumb(&sea, thumb);
    ui_thumb(&(gfx_image_t){timer_pixels, 96, 96, 96}, small);
    ui_controls_t media = {.kind = UI_CONTROL_KEYS,
                           .sides = {{&gfx_icon_previous, NULL}, {&gfx_icon_next, NULL}},
                           .playing = true,
                           .progress = -1};
    ui_controls_t stop = {.kind = UI_CONTROL_STOP, .button = "Stop", .progress = -1};
    ui_controls_t off = {.kind = UI_CONTROL_BUTTON, .button = "Dismiss", .progress = -1};
    static const struct {
        const char *name;
        int controls;
        bool marked, thumb;
        ui_frac_t shown;
    } cases[] = {
        {"strip", 0, false, true, UI_ONE},         {"strip-half", 0, false, true, UI_ONE / 2},
        {"strip-marked", 0, true, true, UI_ONE},   {"strip-stop", 1, false, false, UI_ONE},
        {"strip-button", 2, false, false, UI_ONE}, {"strip-plain", 3, false, false, UI_ONE},
    };
    const ui_controls_t *controls[] = {&media, &stop, &off, NULL};
    gfx_app_layer_t a = {.rgb565 = app};
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        ui_strip_t st = {{cases[i].thumb ? thumb : small, UI_THUMB, UI_THUMB, UI_THUMB},
                         cases[i].marked,
                         "Radio Wave with a long name",
                         "The Bay",
                         controls[cases[i].controls],
                         cases[i].shown};
        gfx_surface_t s = blank();
        gfx_round_t sheet;
        gfx_picture_t above;
        gfx_scene_t scene = {.app = &a};
        ui_strip(&s, &st);
        ui_strip_scene(&st, &sheet, &above, &scene);
        scene.white = layer;
        approve(cases[i].name, &scene);
    }
    /* The volume over an app. */
    gfx_surface_t s = blank();
    gfx_round_t sheet = ui_volume_sheet();
    ui_volume(&s, 100);
    approve("strip-volume", &(gfx_scene_t){.app = &a, .sheet = &sheet, .white = layer});
}

/* The sweep. A text is apart when, drawn against the same screen with that text empty, nothing it
 * adds lands on or next to anything else, and it stays on the screen. */
static uint8_t full[sizeof layer], rest[sizeof layer];
static int sweeps, apart_failures;

static int level_at(const uint8_t *l, int x, int y)
{
    uint8_t b = l[y * GFX_STRIDE_WHITE4(GFX_W) + x / 2];
    return x & 1 ? b >> 4 : b & 15;
}

static void draw(const ui_home_t *h, uint8_t *out)
{
    gfx_surface_t s = blank();
    ui_home(&s, h);
    memcpy(out, layer, sizeof layer);
}

/* Returns whether the text added anything. */
static bool apart(const ui_home_t *with, const ui_home_t *without, const char *what)
{
    bool drawn = false, ok = true;
    draw(with, full);
    draw(without, rest);
    sweeps++;
    for (int y = 0; y < GFX_H && ok; y++) {
        for (int x = 0; x < GFX_W && ok; x++) {
            if (level_at(full, x, y) == level_at(rest, x, y))
                continue;
            drawn = true;
            ok = x >= 2 && x < GFX_W - 2;
            for (int dy = -1; dy <= 1 && ok; dy++)
                for (int dx = -1; dx <= 1 && ok; dx++)
                    if (x + dx >= 0 && x + dx < GFX_W && y + dy >= 0 && y + dy < GFX_H)
                        ok = !level_at(rest, x + dx, y + dy);
            if (!ok && apart_failures++ < 10)
                printf("look %d at %s: the %s touches something at %d,%d\n", with->face->look,
                       with->time, what, x, y);
        }
    }
    return drawn;
}

typedef struct {
    const char *left, *date, *day, *day_month, *here, *notice, *language;
    ui_city_t cities[3];
} names_t;

static const names_t name_sets[] = {
    {"Thu 7 May",
     "Thursday, 7 May",
     "Friday",
     "7 May",
     "Oslo",
     "Alarm 7:00",
     "en",
     {{"Rome", 1, 0}, {"Lima", 2, 0}, {"Oslo", 3, 0}}},
    {"Śr 28 paź",
     "Poniedziałek, 28 października",
     "Poniedziałek",
     "28 października",
     "Rio de Janeiro",
     "Słaba bateria, 10%. Podłącz ładowarkę",
     "pl",
     {{"Wellington", 1, 0}, {"Johannesburg", 2, 0}, {"Los Angeles", 3, 0}}},
    {"Wed 30 Sep",
     "Wednesday, 30 September",
     "Wednesday",
     "30 September",
     "Saint Petersburg",
     "Recording stopped, the card is full",
     "en",
     {{"Ho Chi Minh City", 1, 0}, {"Reykjavík", 2, 0}, {"Buenos Aires", 3, 0}}},
};

static void sweep_one(ui_home_t *h, ui_face_t *f)
{
    ui_home_t g = *h;
    ui_face_t e = *f;
    g.face = &e;
#define FIELD(field, label)                                                                        \
    do {                                                                                           \
        field = "";                                                                                \
        apart(h, &g, label);                                                                       \
        g = *h;                                                                                    \
        g.face = &e;                                                                               \
        e = *f;                                                                                    \
    } while (0)
    if (h->notice) {
        g.notice = "";
        if (!apart(h, &g, "notice") && apart_failures++ < 10)
            printf("look %d at %s does not show the notice\n", f->look, h->time);
        g.notice = h->notice;
    }
    FIELD(g.status.left, "status");
    FIELD(g.date, "date");
    FIELD(g.time, "time");
    FIELD(e.day, "day");
    FIELD(e.day_month, "date");
    FIELD(e.here, "place");
    for (int i = 0; i < 3; i++) {
        ui_city_t c[3];
        memcpy(c, f->cities, sizeof c);
        c[i].name = "";
        e.cities = c;
        apart(h, &g, "city");
        e = *f;
    }
    for (int i = 0; i < 3 && f->words[i]; i++)
        FIELD(e.words[i], "words");
#undef FIELD
}

static void sweep(void)
{
    static const int minutes[] = {0, 5, 7, 35, 59};
    char lines[WORDS_LINES][WORDS_LINE], time[8];
    for (int look = 0; look < 7; look++) {
        for (int set = 0; set < 3; set++) {
            const names_t *n = &name_sets[set];
            for (int hour = 0; hour < 24; hour++) {
                for (int m = 0; m < (look == UI_WORDS ? 12 : 5); m++) {
                    int minute = look == UI_WORDS ? m * 5 : minutes[m];
                    for (int twelve = 0; twelve < 2; twelve++) {
                        ui_city_t c[3];
                        memcpy(c, n->cities, sizeof c);
                        for (int i = 0; i < 3; i++)
                            c[i].hour = (uint8_t)((hour + 5 * i + 3) % 24);
                        ui_face_t f = {.look = (ui_look_t)look,
                                       .hour = (uint8_t)hour,
                                       .minute = (uint8_t)minute,
                                       .twelve = twelve,
                                       .day = n->day,
                                       .day_month = n->day_month,
                                       .letters = {"M", "W", "W", "T", "F", "S", "S"},
                                       .dates = {26, 27, 28, 29, 30, 31, 1},
                                       .today = (uint8_t)(hour % 7),
                                       .rest = 0x60,
                                       .here = n->here,
                                       .cities = c};
                        int count = words(n->language, hour, minute, lines);
                        for (int i = 0; i < count; i++)
                            f.words[i] = lines[i];
                        int shown = twelve ? (hour + 11) % 12 + 1 : hour;
                        snprintf(time, sizeof time, "%d:%02d", shown, minute);
                        ui_home_t h = {
                            .status = {n->left, 3, 78, false, false, false}, .time = time, .date = n->date, .face = &f};
                        sweep_one(&h, &f);
                        h.notice = n->notice;
                        h.status.battery = 10;
                        sweep_one(&h, &f);
                    }
                }
            }
        }
    }
}

int main(void)
{
    system_pictures();
    show_pictures();
    looks();
    cards();
    strips();
    sweep();
    CHECK(sweeps > 10000);
    test_failures += apart_failures;
    TEST_END();
}
