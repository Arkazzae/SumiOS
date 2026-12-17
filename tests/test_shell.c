/* The system screens driven by scripts of keys with times. */
#include <math.h>
#include <string.h>

#include "shell/shell.h"
#include "test.h"

#define MS     1000LL
#define MINUTE (60 * 1000 * MS)

static const ui_app_t apps[12] = {
    {"Clock", &gfx_icon_clock},           {"Weather", &gfx_icon_weather},
    {"Files", &gfx_icon_files},           {"Music", &gfx_icon_music},
    {"Notes", &gfx_icon_notes},           {"Snake", &gfx_icon_snake},
    {"Calculator", &gfx_icon_calculator}, {"Terminal", &gfx_icon_terminal},
    {"Recorder", &gfx_icon_recorder},     {"Remote", &gfx_icon_remote},
    {"Żółty kot", &gfx_icon_store},       {"Settings", &gfx_icon_settings},
};
static const shell_config_t config = {apps, 12, 11, "0.1.0"};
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

static void start(shell_t *sh)
{
    shell_start(sh, &config, 7);
    draw(sh, 0);
}

static const char *found(const shell_t *sh, int i)
{
    int item = sh->found[i];
    return item < SHELL_APPS_MAX ? apps[item].name : NULL;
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
    CHECK_EQ(shell_open(&sh), 1);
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
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    CHECK_EQ(shell_open(&sh), -1);
    /* The choice is told once. Esc chooses nothing. */
    CHECK_EQ(shell_answer(&sh), 1);
    CHECK_EQ(shell_answer(&sh), -1);
    shell_refuse(&sh, &missing);
    press(&sh, OS_KEY_ESC, 0);
    CHECK(!sh.dialog_open);
    CHECK_EQ(shell_answer(&sh), -1);

    /* Settings is the shell's own. */
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_LEFT, 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(shell_open(&sh), -1);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    press(&sh, OS_KEY_ESC, 0);
    CHECK_EQ(sh.screen, SHELL_HOME);
}

static void searches(void)
{
    shell_t sh;
    start(&sh);
    press(&sh, OS_KEY_ENTER, 0);
    type(&sh, "n", 0);
    CHECK_EQ(sh.screen, SHELL_SEARCH);
    /* At the start of a word first, in the order of the row, then inside words. */
    CHECK_EQ(sh.found_count, 6);
    CHECK(!strcmp(found(&sh, 0), "Notes"));
    CHECK(!strcmp(found(&sh, 1), "Snake"));
    CHECK(!strcmp(found(&sh, 2), "Terminal"));
    CHECK_EQ(sh.found[3], 11);
    CHECK_EQ(sh.found[5], SHELL_APPS_MAX + 3); /* Version */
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
    CHECK_EQ(sh.launcher.target, 5);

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

    /* Settings are found as well and open on their row. */
    type(&sh, "batt", 0);
    CHECK_EQ(sh.found[0], SHELL_APPS_MAX + 2);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    CHECK_EQ(sh.row, 2);
    CHECK_EQ(sh.launcher.target, 11);

    /* A held Backspace leaves as well once the field is empty. */
    shell_go_home(&sh);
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
        {"mussic", 3},  {"ntoes", 4},    {"setings", 11}, {"brigthness", SHELL_APPS_MAX},
        {"zlty", 10},   {"qqq", -1},     {"calcualtor", 6}, {"xy", -1}, {"veersion", SHELL_APPS_MAX + 3},
        {"tmie", SHELL_APPS_MAX + 1},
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

static void settings(void)
{
    shell_t sh;
    start(&sh);
    type(&sh, "sett", 0);
    press(&sh, OS_KEY_ENTER, 0);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    CHECK_EQ(sh.row, 0);
    CHECK_EQ(shell_backlight(&sh), 179);
    for (int i = 0; i < 5; i++)
        key(&sh, OS_KEY_RIGHT, i ? OS_REPEAT : OS_PRESS, 0);
    CHECK_EQ(sh.brightness, 10);
    CHECK_EQ(shell_backlight(&sh), 255);
    CHECK_EQ(shell_changes(&sh), SHELL_BRIGHTNESS);
    CHECK_EQ(shell_changes(&sh), 0);
    for (int i = 0; i < 12; i++)
        press(&sh, OS_KEY_LEFT, 0);
    CHECK_EQ(sh.brightness, 1);
    CHECK_EQ(shell_backlight(&sh), 26);
    CHECK_EQ(shell_changes(&sh), SHELL_BRIGHTNESS);

    /* Down to the time, which is not set, so it starts at noon. */
    press(&sh, OS_KEY_UP, 0);
    press(&sh, OS_KEY_DOWN, 0);
    CHECK_EQ(sh.row, 1);
    press(&sh, OS_KEY_LEFT, 0);
    CHECK_EQ(sh.brightness, 1);
    int64_t t = 75 * MINUTE + 30 * 1000 * MS;
    press(&sh, OS_KEY_ENTER, t);
    CHECK_EQ(sh.edit, 12 * 60);
    for (int i = 0; i < 14; i++)
        press(&sh, OS_KEY_DOWN, t);
    CHECK_EQ(sh.edit, 22 * 60);
    press(&sh, OS_KEY_RIGHT, t);
    for (int i = 0; i < 20; i++)
        key(&sh, OS_KEY_UP, i ? OS_REPEAT : OS_PRESS, t);
    CHECK_EQ(sh.edit, 22 * 60 + 20);
    press(&sh, OS_KEY_LEFT, t);
    press(&sh, OS_KEY_UP, t);
    press(&sh, OS_KEY_UP, t);
    CHECK_EQ(sh.edit, 20);
    /* Esc forgets it. */
    press(&sh, OS_KEY_ESC, t);
    CHECK(!sh.editing);
    CHECK(!sh.clock_known);
    CHECK_EQ(sh.screen, SHELL_SETTINGS);
    press(&sh, OS_KEY_ENTER, t);
    press(&sh, OS_KEY_UP, t);
    press(&sh, OS_KEY_ENTER, t);
    CHECK(sh.clock_known);
    CHECK_EQ(shell_changes(&sh), SHELL_CLOCK);
    CHECK_EQ(shell_seconds(&sh, t), 13 * 3600);
    CHECK_EQ(shell_seconds(&sh, t + 61 * 1000 * MS), 13 * 3600 + 61);

    /* Read only rows. */
    press(&sh, OS_KEY_DOWN, t);
    press(&sh, OS_KEY_ENTER, t);
    press(&sh, OS_KEY_RIGHT, t);
    press(&sh, OS_KEY_DOWN, t);
    press(&sh, OS_KEY_DOWN, t);
    CHECK_EQ(sh.row, 3);
    CHECK(!sh.editing);
    CHECK_EQ(shell_changes(&sh), 0);
    /* Every row fits, so the list never scrolls. */
    CHECK_EQ(sh.scroll.target, 0);
}

static void time_facts(void)
{
    shell_t sh;
    start(&sh);
    CHECK(!sh.clock_known);
    CHECK_EQ(shell_seconds(&sh, 61 * 1000 * MS), 61);
    shell_time(&sh, 23 * 3600 + 59 * 60 + 30, 10 * MINUTE);
    CHECK(sh.clock_known);
    CHECK_EQ(shell_due(&sh), INT64_MIN);
    draw(&sh, 10 * MINUTE);
    CHECK_EQ(shell_due(&sh), 10 * MINUTE + 30 * 1000 * MS);
    /* The same time again changes nothing. */
    shell_time(&sh, 23 * 3600 + 59 * 60 + 40, 10 * MINUTE + 10 * 1000 * MS);
    CHECK_EQ(shell_due(&sh), 10 * MINUTE + 30 * 1000 * MS);
    CHECK_EQ(shell_seconds(&sh, 10 * MINUTE + 31 * 1000 * MS), 1);
    shell_time(&sh, SHELL_TIME_UNKNOWN, 11 * MINUTE);
    CHECK(!sh.clock_known);
    CHECK_EQ(shell_seconds(&sh, 11 * MINUTE), 11 * 60);
}

static void quiet(void)
{
    shell_t sh;
    start(&sh);
    /* Without a time nothing changes by itself. With one, the next frame is at the next minute. */
    CHECK_EQ(shell_due(&sh), INT64_MAX);
    shell_time(&sh, 0, 0);
    draw(&sh, 90 * 1000 * MS);
    CHECK_EQ(shell_due(&sh), 2 * MINUTE);

    /* Keys that do nothing and facts that do not change draw nothing. */
    static const uint16_t idle[] = {OS_KEY_UP, OS_KEY_DOWN, OS_KEY_LEFT, OS_KEY_ESC, OS_KEY_BACKSPACE,
                                    ' ', OS_KEY_TAB};
    for (size_t i = 0; i < sizeof idle / sizeof *idle; i++)
        press(&sh, idle[i], 100 * 1000 * MS);
    shell_status(&sh, 100, 0);
    shell_time(&sh, 100, 100 * 1000 * MS);
    shell_go_home(&sh);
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
    }
    return (uint16_t)c;
}

/* Home from every screen, also with a dialog open or the time half set. `d` opens a dialog. */
static void home_from_everywhere(void)
{
    static const char *const scripts[] = {"", "R", "Rx", "RLE", "RLEDE", "REd", "Rxd"};
    for (size_t i = 0; i < sizeof scripts / sizeof *scripts; i++) {
        shell_t sh;
        start(&sh);
        for (const char *p = scripts[i]; *p; p++) {
            if (*p == 'd')
                shell_refuse(&sh, &missing);
            else
                press(&sh, scripted(*p), 0);
        }
        draw(&sh, 0);
        shell_go_home(&sh);
        CHECK_EQ(sh.screen, SHELL_HOME);
        CHECK(!sh.dialog_open);
        CHECK(!sh.editing);
        CHECK(!sh.clock_known);
        press(&sh, OS_KEY_ENTER, 0);
        CHECK_EQ(sh.screen, SHELL_LAUNCHER);
    }
}

static uint32_t seed = 12345;

static uint32_t rnd(uint32_t n)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) % n;
}

/* Random keys at random times. After each frame the layer is what a fresh drawing gives, and
 * columns outside what has to be sent did not change. */
static void random_keys(void)
{
    static const uint16_t codes[] = {OS_KEY_UP,        OS_KEY_DOWN,   OS_KEY_LEFT, OS_KEY_RIGHT,
                                     OS_KEY_ENTER,     OS_KEY_ESC,    OS_KEY_TAB,  OS_KEY_BACKSPACE,
                                     OS_KEY_DELETE,    ' ',           'a',         'e',
                                     'm',              'o',           's',         'z',
                                     'Q',              '~',           0x105,       0x17b};
    static uint8_t before[sizeof layer], clean[sizeof layer];
    shell_t sh;
    start(&sh);
    int64_t now = 0;
    int frames = 0;
    for (int i = 0; i < 10000; i++) {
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
        uint32_t what = rnd(100);
        if (what < 2)
            shell_go_home(&sh);
        else if (what < 4)
            shell_status(&sh, (uint8_t)rnd(101), (uint8_t)rnd(4));
        else if (what < 5)
            shell_time(&sh, rnd(2) ? SHELL_TIME_UNKNOWN : (int32_t)rnd(86400), now);
        else
            key(&sh, codes[rnd(sizeof codes / sizeof *codes)], (os_key_kind_t)rnd(3), now);
        if (shell_open(&sh) >= 0)
            shell_refuse(&sh, &missing);
        shell_changes(&sh);

        CHECK(sh.screen <= SHELL_SETTINGS);
        CHECK(sh.launcher.target >= 0 && sh.launcher.target < 12);
        CHECK(sh.row >= 0 && sh.row < SHELL_ROWS);
        CHECK(sh.brightness >= 1 && sh.brightness <= 10);
        CHECK(sh.found_selected <= sh.found_count && sh.typed_len <= SHELL_TYPED_MAX);
        CHECK(strlen(sh.typed) == sh.typed_len);
        CHECK(sh.screen != SHELL_SEARCH || sh.typed_len > 0);

        if (i % 8 || shell_due(&sh) > now)
            continue;
        frames++;
        memcpy(before, layer, sizeof layer);
        shell_t copy = sh;
        gfx_surface_t s = draw_into(&sh, layer, now);
        memset(clean, 0, sizeof clean);
        draw_into(&copy, clean, now);
        CHECK(!memcmp(layer, clean, sizeof layer));
        CHECK(s.dirty_x0 % 8 == 0 && s.dirty_x1 % 8 == 0);
        for (int y = 0; y < GFX_H; y++) {
            int row = y * GFX_STRIDE_WHITE4(GFX_W);
            for (int x = 0; x < GFX_W; x += 2)
                if (x < s.dirty_x0 || x >= s.dirty_x1)
                    CHECK(layer[row + x / 2] == before[row + x / 2]);
        }
    }
    printf("%d random frames\n", frames);
    CHECK(frames > 500);
}

int main(void)
{
    launcher_wraps();
    redirects();
    opens();
    searches();
    typos();
    settings();
    time_facts();
    quiet();
    home_from_everywhere();
    random_keys();
    TEST_END();
}
