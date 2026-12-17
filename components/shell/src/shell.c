#include "shell/shell.h"

#include <string.h>

#include "find.h"
#include "gfx/shape.h"
#include "text.h"
#include "ui/home.h"
#include "ui/list.h"
#include "ui/search.h"

#define MINUTE_US (60 * 1000000LL)

enum { VISIBLE_ROWS = 4, LOW_BATTERY = 15 };
enum { ROW_BRIGHTNESS, ROW_TIME, ROW_BATTERY, ROW_VERSION };

static const text_t row_names[SHELL_ROWS] = {TEXT_BRIGHTNESS, TEXT_TIME, TEXT_BATTERY,
                                             TEXT_VERSION};
static const gfx_icon_t *const row_icons[SHELL_ROWS] = {&gfx_icon_moon, &gfx_icon_clock,
                                                        &gfx_icon_battery, &gfx_icon_install};

static int64_t floor_div(int64_t a, int64_t b)
{
    return a / b - (a % b < 0);
}

static int wrap(int i, int n)
{
    return (i % n + n) % n;
}

static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void redraw(shell_t *sh)
{
    sh->due = INT64_MIN;
}

static int minutes_at(const shell_t *sh, int64_t t)
{
    return (int)wrap((int)(floor_div(t - sh->midnight, MINUTE_US) % 1440), 1440);
}

/* "9:41". `out` has room for 6 bytes. */
static const char *clock_text(char *out, int minutes)
{
    char *p = out;
    int h = minutes / 60, m = minutes % 60;
    if (h >= 10)
        *p++ = (char)('0' + h / 10);
    *p++ = (char)('0' + h % 10);
    *p++ = ':';
    *p++ = (char)('0' + m / 10);
    *p++ = (char)('0' + m % 10);
    *p = 0;
    return out;
}

/* "78%". `out` has room for 5 bytes. */
static const char *percent_text(char *out, unsigned v)
{
    char *p = out;
    if (v >= 100)
        *p++ = (char)('0' + v / 100);
    if (v >= 10)
        *p++ = (char)('0' + v / 10 % 10);
    *p++ = (char)('0' + v % 10);
    *p++ = '%';
    *p = 0;
    return out;
}

static const char *say(const shell_t *sh, text_t id)
{
    return text_in(sh->language, id);
}

static const char *name_in(const shell_t *sh, int item, const char *language)
{
    return item < SHELL_APPS_MAX ? sh->config->apps[item].name
                                 : text_in(language, row_names[item - SHELL_APPS_MAX]);
}

static const char *item_name(const shell_t *sh, int item)
{
    return name_in(sh, item, sh->language);
}

/* A row is found by its English name as well. */
static int match(const shell_t *sh, int item)
{
    int a = find_match(item_name(sh, item), sh->typed);
    int b = find_match(name_in(sh, item, NULL), sh->typed);
    return a < 0 || (b >= 0 && b < a) ? b : a;
}

static int distance(const shell_t *sh, int item)
{
    int a = find_distance(item_name(sh, item), sh->typed);
    int b = find_distance(name_in(sh, item, NULL), sh->typed);
    return a < b ? a : b;
}

static int items(const shell_t *sh, int i)
{
    return i < sh->config->count ? i : SHELL_APPS_MAX + i - sh->config->count;
}

static void search(shell_t *sh)
{
    int total = sh->config->count + SHELL_ROWS, best = -1, best_distance = 255, chars = 0;
    for (const char *p = sh->typed; *p; p++)
        chars += (*p & 0xc0) != 0x80;
    sh->found_count = 0;
    sh->found_selected = 0;
    sh->suggestion = false;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < total; i++)
            if (match(sh, items(sh, i)) == pass)
                sh->found[sh->found_count++] = (uint8_t)items(sh, i);
    if (sh->found_count)
        return;
    for (int i = 0; i < total; i++) {
        int d = distance(sh, items(sh, i));
        if (d < best_distance) {
            best = items(sh, i);
            best_distance = d;
        }
    }
    if (best >= 0 && best_distance * 3 <= chars) {
        sh->found[sh->found_count++] = (uint8_t)best;
        sh->suggestion = true;
    }
}

static void go(shell_t *sh, shell_screen_t screen)
{
    sh->screen = (uint8_t)screen;
    sh->editing = 0;
    redraw(sh);
}

/* The first row on screen, moved as little as needed to show the selected row and the next. */
static int scroll_top(int top, int row)
{
    int last = (int)SHELL_ROWS - VISIBLE_ROWS;
    top = clamp(top, row + 2 - VISIBLE_ROWS, row);
    return clamp(top, 0, last > 0 ? last : 0);
}

static void open_settings(shell_t *sh, int row)
{
    go(sh, SHELL_SETTINGS);
    sh->row = (int8_t)row;
    ui_spring_rest(&sh->scroll, (float)scroll_top(0, row));
}

/* The launcher shows the chosen app when it comes back. */
static void choose(shell_t *sh, int item)
{
    if (item >= SHELL_APPS_MAX) {
        ui_spring_rest(&sh->launcher, (float)sh->config->settings);
        open_settings(sh, item - SHELL_APPS_MAX);
        return;
    }
    ui_spring_rest(&sh->launcher, (float)item);
    if (item == sh->config->settings)
        open_settings(sh, ROW_BRIGHTNESS);
    else
        sh->open = item;
}

/* Adds what the key types to the search. False when it types nothing or the field is full. */
static bool type(shell_t *sh, os_key_t key)
{
    char text[3];
    size_t n = os_key_text(&key, text);
    if (!n || sh->typed_len + n > SHELL_TYPED_MAX)
        return false;
    memcpy(sh->typed + sh->typed_len, text, n);
    sh->typed_len = (uint8_t)(sh->typed_len + n);
    sh->typed[sh->typed_len] = 0;
    search(sh);
    return true;
}

/* Any character but a space starts a search with itself. */
static void start_search(shell_t *sh, os_key_t key)
{
    if (key.code == ' ' || key.kind != OS_PRESS)
        return;
    sh->typed_len = 0;
    sh->typed[0] = 0;
    if (!type(sh, key))
        return;
    sh->back = sh->screen;
    go(sh, SHELL_SEARCH);
}

/* The row of apps wraps, so the target is kept within it: the spring moves by whole turns with it,
 * which looks the same. */
static void move_launcher(shell_t *sh, int step, int64_t now)
{
    int count = sh->config->count;
    if (!count)
        return;
    int target = (int)sh->launcher.target + step;
    int turn = target - wrap(target, count);
    sh->launcher.target -= (float)turn;
    ui_spring_to(&sh->launcher, (float)(target - turn), now);
    redraw(sh);
}

static void home_key(shell_t *sh, os_key_t key)
{
    if (key.kind != OS_PRESS)
        return;
    if (key.code == OS_KEY_ENTER || key.code == OS_KEY_RIGHT)
        go(sh, SHELL_LAUNCHER);
    else
        start_search(sh, key);
}

static void launcher_key(shell_t *sh, os_key_t key, int64_t now)
{
    bool press = key.kind == OS_PRESS;
    if (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT)
        move_launcher(sh, key.code == OS_KEY_LEFT ? -1 : 1, now);
    else if (!press)
        return;
    else if (key.code == OS_KEY_ENTER && sh->config->count)
        choose(sh, (int)sh->launcher.target);
    else if (key.code == OS_KEY_ESC)
        go(sh, SHELL_HOME);
    else
        start_search(sh, key);
}

static void search_key(shell_t *sh, os_key_t key)
{
    bool press = key.kind == OS_PRESS;
    switch (key.code) {
    case OS_KEY_UP:
    case OS_KEY_DOWN:
        if (sh->found_count) {
            int step = key.code == OS_KEY_UP ? -1 : 1;
            int i = clamp(sh->found_selected + step, 0, sh->found_count - 1);
            if (i != sh->found_selected) {
                sh->found_selected = (uint8_t)i;
                redraw(sh);
            }
        }
        return;
    case OS_KEY_BACKSPACE:
    case OS_KEY_DELETE:
        do
            sh->typed_len--;
        while (sh->typed_len && (sh->typed[sh->typed_len] & 0xc0) == 0x80);
        sh->typed[sh->typed_len] = 0;
        if (!sh->typed_len) {
            go(sh, sh->back);
            return;
        }
        search(sh);
        redraw(sh);
        return;
    case OS_KEY_ESC:
        if (press)
            go(sh, sh->back);
        return;
    case OS_KEY_ENTER:
        if (press && sh->found_count)
            choose(sh, sh->found[sh->found_selected]);
        return;
    }
    if (type(sh, key))
        redraw(sh);
}

static void edit_key(shell_t *sh, os_key_t key, int64_t now)
{
    bool press = key.kind == OS_PRESS;
    int h = sh->edit / 60, m = sh->edit % 60, step = key.code == OS_KEY_UP ? 1 : -1;
    switch (key.code) {
    case OS_KEY_UP:
    case OS_KEY_DOWN:
        if (sh->editing == 1)
            h = wrap(h + step, 24);
        else
            m = wrap(m + step, 60);
        sh->edit = (int16_t)(h * 60 + m);
        break;
    case OS_KEY_LEFT:
    case OS_KEY_RIGHT:
        sh->editing = key.code == OS_KEY_LEFT ? 1 : 2;
        break;
    case OS_KEY_ENTER:
        if (!press)
            return;
        sh->midnight = now - sh->edit * MINUTE_US;
        sh->clock_known = true;
        sh->changes |= SHELL_CLOCK;
        sh->editing = 0;
        break;
    case OS_KEY_ESC:
        if (!press)
            return;
        sh->editing = 0;
        break;
    default:
        return;
    }
    redraw(sh);
}

static void settings_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (sh->editing) {
        edit_key(sh, key, now);
        return;
    }
    bool press = key.kind == OS_PRESS;
    switch (key.code) {
    case OS_KEY_UP:
    case OS_KEY_DOWN: {
        int row = clamp(sh->row + (key.code == OS_KEY_UP ? -1 : 1), 0, SHELL_ROWS - 1);
        int top = scroll_top((int)sh->scroll.target, row);
        if (top != (int)sh->scroll.target)
            ui_spring_to(&sh->scroll, (float)top, now);
        if (row != sh->row) {
            sh->row = (int8_t)row;
            redraw(sh);
        }
        return;
    }
    case OS_KEY_LEFT:
    case OS_KEY_RIGHT: {
        int b = clamp(sh->brightness + (key.code == OS_KEY_LEFT ? -1 : 1), 1, 10);
        if (sh->row == ROW_BRIGHTNESS && b != sh->brightness) {
            sh->brightness = (uint8_t)b;
            sh->changes |= SHELL_BRIGHTNESS;
            redraw(sh);
        }
        return;
    }
    case OS_KEY_ENTER:
        if (press && sh->row == ROW_TIME) {
            sh->edit = (int16_t)(sh->clock_known ? minutes_at(sh, now) : 12 * 60);
            sh->editing = 1;
            redraw(sh);
        }
        return;
    case OS_KEY_ESC:
        if (press)
            go(sh, SHELL_LAUNCHER);
        return;
    }
}

static void dialog_key(shell_t *sh, os_key_t key)
{
    if (sh->dialog.choices[1] && (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT)) {
        int selected = key.code == OS_KEY_RIGHT;
        if (selected != sh->dialog.selected) {
            sh->dialog.selected = selected;
            redraw(sh);
        }
    } else if (key.kind == OS_PRESS && (key.code == OS_KEY_ENTER || key.code == OS_KEY_ESC)) {
        sh->answer = (int8_t)(key.code == OS_KEY_ENTER ? sh->dialog.selected : -1);
        sh->dialog_open = false;
        redraw(sh);
    }
}

void shell_start(shell_t *sh, const shell_config_t *config, uint8_t brightness)
{
    *sh = (shell_t){
        .config = config,
        .brightness = (uint8_t)clamp(brightness, 1, 10),
        .battery = 100,
        .answer = -1,
        .open = -1,
        .due = INT64_MIN,
        .drawn_x0 = 0,
        .drawn_x1 = GFX_W,
    };
    ui_spring_rest(&sh->launcher, 0);
    ui_spring_rest(&sh->scroll, 0);
}

void shell_language(shell_t *sh, const char *language)
{
    sh->language = language;
    redraw(sh);
}

void shell_status(shell_t *sh, uint8_t battery, uint8_t wifi_bars)
{
    if (battery == sh->battery && wifi_bars == sh->wifi)
        return;
    sh->battery = battery;
    sh->wifi = wifi_bars;
    if (sh->screen != SHELL_SEARCH)
        redraw(sh);
}

void shell_time(shell_t *sh, int32_t seconds, int64_t now)
{
    bool known = seconds != SHELL_TIME_UNKNOWN;
    int64_t midnight = known ? now - seconds * 1000000LL : 0;
    if (known == sh->clock_known &&
        floor_div(now - midnight, MINUTE_US) == floor_div(now - sh->midnight, MINUTE_US))
        return;
    sh->clock_known = known;
    sh->midnight = midnight;
    redraw(sh);
}

int32_t shell_seconds(const shell_t *sh, int64_t now)
{
    return (int32_t)wrap((int)(floor_div(now - sh->midnight, 1000000) % 86400), 86400);
}

void shell_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (key.kind == OS_RELEASE)
        return;
    if (sh->dialog_open) {
        dialog_key(sh, key);
        return;
    }
    switch (sh->screen) {
    case SHELL_HOME:
        home_key(sh, key);
        break;
    case SHELL_LAUNCHER:
        launcher_key(sh, key, now);
        break;
    case SHELL_SEARCH:
        search_key(sh, key);
        break;
    case SHELL_SETTINGS:
        settings_key(sh, key, now);
        break;
    }
}

void shell_go_home(shell_t *sh)
{
    if (sh->screen != SHELL_HOME || sh->dialog_open)
        go(sh, SHELL_HOME);
    sh->dialog_open = false;
}

int shell_open(shell_t *sh)
{
    int app = sh->open;
    sh->open = -1;
    return app;
}

void shell_refuse(shell_t *sh, const ui_dialog_t *dialog)
{
    sh->dialog = *dialog;
    sh->dialog_open = true;
    redraw(sh);
}

int shell_answer(shell_t *sh)
{
    int answer = sh->answer;
    sh->answer = -1;
    return answer;
}

void shell_redraw(shell_t *sh)
{
    sh->drawn_x0 = 0;
    sh->drawn_x1 = GFX_W;
    redraw(sh);
}

unsigned shell_changes(shell_t *sh)
{
    unsigned changes = sh->changes;
    sh->changes = 0;
    return changes;
}

uint8_t shell_backlight(const shell_t *sh)
{
    return (uint8_t)((sh->brightness * 255 + 5) / 10);
}

int64_t shell_due(const shell_t *sh)
{
    return sh->due;
}

static ui_status_t status(const shell_t *sh, const char *left)
{
    return (ui_status_t){left, sh->wifi, sh->battery};
}

static void draw_home(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    char time[6], low[64];
    const char *line = NULL;
    if (sh->battery < LOW_BATTERY)
        line = text_battery_low(sh->language, low, sizeof low, sh->battery);
    else if (!sh->clock_known)
        line = say(sh, TEXT_SET_THE_TIME);
    ui_home(s, &(ui_home_t){.status = status(sh, NULL),
                            .time = sh->clock_known ? clock_text(time, minutes_at(sh, at)) : NULL,
                            .notice = line});
}

static void draw_launcher(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    char time[6];
    float position = ui_spring_at(&sh->launcher, at);
    const char *left = sh->clock_known ? clock_text(time, minutes_at(sh, at)) : NULL;
    ui_launcher(s, &(ui_launcher_t){status(sh, left), sh->config->apps, sh->config->count,
                                    (ui_frac_t)(position * UI_ONE)});
}

static void draw_search(const shell_t *sh, gfx_surface_t *s)
{
    const char *kinds[2] = {say(sh, TEXT_APP), say(sh, TEXT_SETTING)};
    const char *message = NULL, *completion = NULL;
    int shown = 3;
    if (!sh->found_count || sh->suggestion) {
        message = say(sh, sh->suggestion ? TEXT_DID_YOU_MEAN : TEXT_NO_RESULTS);
        shown = 2;
    }
    int first = clamp(sh->found_selected - shown + 1, 0, sh->found_count);
    ui_result_t results[3];
    int count = 0;
    for (int i = first; i < sh->found_count && count < shown; i++, count++) {
        int item = sh->found[i];
        bool setting = item >= SHELL_APPS_MAX;
        results[count] =
            (ui_result_t){setting ? row_icons[item - SHELL_APPS_MAX] : sh->config->apps[item].icon,
                          item_name(sh, item), kinds[setting]};
    }
    if (sh->found_count && !sh->suggestion) {
        const char *name = item_name(sh, sh->found[sh->found_selected]);
        if (!find_distance(name, sh->typed))
            completion = name + find_skip(name, sh->typed);
    }
    ui_search(s, &(ui_search_t){sh->typed, completion, message, results, count,
                                sh->found_selected - first});
}

static void draw_settings(const shell_t *sh, gfx_surface_t *s, int64_t at)
{
    char brightness[5], time[6], battery[5];
    ui_row_t rows[SHELL_ROWS];
    for (int i = 0; i < SHELL_ROWS; i++)
        rows[i] = (ui_row_t){row_icons[i], say(sh, row_names[i]), NULL, UI_NO_SWITCH};
    rows[ROW_BRIGHTNESS].value = percent_text(brightness, sh->brightness * 10u);
    if (sh->editing) {
        rows[ROW_TIME].label = say(sh, sh->editing == 1 ? TEXT_SET_HOURS : TEXT_SET_MINUTES);
        rows[ROW_TIME].value = clock_text(time, sh->edit);
    } else {
        rows[ROW_TIME].value =
            sh->clock_known ? clock_text(time, minutes_at(sh, at)) : say(sh, TEXT_NOT_SET);
    }
    rows[ROW_BATTERY].value = percent_text(battery, sh->battery);
    rows[ROW_VERSION].value = sh->config->version;
    float scroll = ui_spring_at(&sh->scroll, at);
    ui_list(s, &(ui_list_t){status(sh, NULL), say(sh, TEXT_SETTINGS), rows, SHELL_ROWS, sh->row,
                            (ui_frac_t)(scroll * UI_ONE)});
}

static bool clock_shown(const shell_t *sh)
{
    return sh->clock_known && sh->screen != SHELL_SEARCH && !sh->editing;
}

void shell_draw(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    gfx_surface_clip(s,
                     &(gfx_rect_t){sh->drawn_x0, 0, (int16_t)(sh->drawn_x1 - sh->drawn_x0), GFX_H});
    gfx_clear(s, UI_BACKGROUND);
    gfx_surface_clip(s, NULL);
    gfx_surface_clean(s);

    switch (sh->screen) {
    case SHELL_HOME:
        draw_home(sh, s, at);
        break;
    case SHELL_LAUNCHER:
        draw_launcher(sh, s, at);
        break;
    case SHELL_SEARCH:
        draw_search(sh, s);
        break;
    case SHELL_SETTINGS:
        draw_settings(sh, s, at);
        break;
    }
    if (sh->dialog_open) {
        gfx_rect(s, 0, 0, GFX_W, GFX_H, (gfx_ink_t){UI_BACKGROUND, UI_DIM_ALPHA});
        ui_dialog(s, &sh->dialog);
    }

    int16_t x0 = s->dirty_x0 < sh->drawn_x0 ? s->dirty_x0 : sh->drawn_x0;
    int16_t x1 = s->dirty_x1 > sh->drawn_x1 ? s->dirty_x1 : sh->drawn_x1;
    sh->drawn_x0 = s->dirty_x0;
    sh->drawn_x1 = s->dirty_x1;
    s->dirty_x0 = (int16_t)(x0 & ~7);
    s->dirty_x1 = (int16_t)((x1 + 7) & ~7);
    *scene = (gfx_scene_t){.white = s->pixels};

    const ui_spring_t *moves = sh->screen == SHELL_LAUNCHER   ? &sh->launcher
                               : sh->screen == SHELL_SETTINGS ? &sh->scroll
                                                              : NULL;
    if (moves && !ui_spring_settled(moves, at))
        sh->due = INT64_MIN;
    else if (clock_shown(sh))
        sh->due = sh->midnight + (floor_div(at - sh->midnight, MINUTE_US) + 1) * MINUTE_US;
    else
        sh->due = INT64_MAX;
}
