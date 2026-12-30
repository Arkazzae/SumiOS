/* Home: the time in one of nine looks, or beside what runs. */
#include "internal.h"
#include "shell/date.h"

#include <stdio.h>

#include "gfx/number.h"
#include "gfx/shape.h"
#include "ui/home.h"
#include "words.h"

enum { LOW_BATTERY = 15, WEEKEND = 0x60 };

_Static_assert(TEXT_WEEKDAY_7 == TEXT_WEEKDAY_1 + 6 &&
                   TEXT_WEEKDAY_SHORT_7 == TEXT_WEEKDAY_SHORT_1 + 6,
               "the days are in order in en.json");
_Static_assert(TEXT_FACE_9 == TEXT_FACE_1 + SHELL_LOOKS - 1, "the looks are in order in en.json");

/* Three cities in other zones that most people know: the first three of Tokyo, London, New York
 * and Dubai not in the zone of the device, shown from east to west. Each name fits its column in
 * every language, which test_shell checks. */
const uint8_t home_world[HOME_WORLD] = {7, 1, 3, 9};

/* The first `n` characters of `text`. */
static const char *first(char *out, size_t size, const char *text, int n)
{
    const char *p = text, *end = text + strlen(text);
    while (n-- && gfx_utf8(&p, end))
        ;
    size_t len = (size_t)(p - text) < size ? (size_t)(p - text) : size - 1;
    memcpy(out, text, len);
    out[len] = 0;
    return out;
}

static const char *month_name(const shell_t *sh, const date_t *d)
{
    return say(sh, (text_t)(TEXT_MONTH_1 + d->month - 1));
}

/* The month is cut to three letters, which is how most languages shorten it. */
const char *short_date(const shell_t *sh, char out[32], int64_t at)
{
    char month[16];
    if (!sh->clock_known)
        return NULL;
    date_t d = date_of(local_minutes(sh, at) / 1440);
    return text_date_short(sh->settings.language, out, 32,
                           say(sh, (text_t)(TEXT_WEEKDAY_SHORT_1 + d.weekday)), d.day,
                           first(month, sizeof month, month_name(sh, &d), 3));
}

const char *short_day(const shell_t *sh, char out[32], int32_t days)
{
    char month[16];
    date_t d = date_of(days);
    return text_day_month(sh->settings.language, out, 32, d.day,
                          first(month, sizeof month, month_name(sh, &d), 3));
}

static const ui_city_t *world(const shell_t *sh, ui_city_t out[3], int64_t at)
{
    int32_t utc = utc_minutes(sh, at), offset[3];
    for (int i = 0, n = 0; n < 3; i++) {
        int city = home_world[i];
        if (city_same_zone(city, sh->settings.city))
            continue;
        int32_t by = city_offset(city, utc), minute = ((utc + by) % 1440 + 1440) % 1440;
        ui_city_t c = {city_name(sh->settings.language, city), (uint8_t)(minute / 60),
                       (uint8_t)(minute % 60)};
        int k = n++;
        for (; k && offset[k - 1] < by; k--) { /* East first. */
            out[k] = out[k - 1];
            offset[k] = offset[k - 1];
        }
        out[k] = c;
        offset[k] = by;
    }
    return out;
}

/* Only a calendar card that has not rung yet can be folded into the day view. The usual
 * controls and alerts keep the whole screen. */
static const shell_card_t *appointment(const shell_t *sh)
{
    if (sh->thing_count != 1 || sh->controls || sh->things[0] >= SHELL_CARDS)
        return NULL;
    const shell_card_t *c = &sh->cards[sh->things[0]];
    return !c->done && !strcmp(c->id, "calendar") ? c : NULL;
}

static void line(gfx_surface_t *s, int x, int y, const char *text, int width, const gfx_font_t *font,
                 unsigned shade, gfx_align_t align)
{
    gfx_style_t style = ui_style(font, shade, align);
    gfx_text_ellipsis(s, x, y, text, strlen(text), width, &style);
}

static void information(const shell_t *sh, gfx_surface_t *s, int64_t at, int face,
                        const char *notice, bool bell)
{
    char time[9], date[32], value[32];
    const os_forecast_t *f = &sh->forecast;
    bool weather = face == SHELL_WEATHER;
    const char *left = short_date(sh, date, at);
    if (weather && f->first)
        left = f->place.name;
    ui_status_t top = status(sh, notice ? notice : left);
    top.bell = bell;
    ui_status(s, &top);
    gfx_style_t clock = ui_style(UI_FONT_CLOCK_LIVE, UI_FOCUS, GFX_LEFT);
    clock.track = UI_TRACK_CLOCK_LIVE;
    const char *t = sh->clock_known ? clock_text(sh, time, local_minutes(sh, at)) : "--:--";
    gfx_text(s, 10, 64, t, strlen(t), &clock);

    if (!weather) {
        const shell_card_t *event = appointment(sh);
        line(s, 228, 61, say(sh, TEXT_FACE_9), 91, UI_FONT_VALUE_STRONG, UI_STATUS, GFX_RIGHT);
        gfx_rect(s, 12, 78, 216, 1, (gfx_ink_t){UI_SHEET, 255});
        line(s, 12, 101, event ? event->title : say(sh, TEXT_NO_EVENT), 216, UI_FONT_APP,
             UI_FOCUS, GFX_LEFT);
        line(s, 12, 122, event ? event->line : say(sh, TEXT_OPEN_CALENDAR), 216, UI_FONT_VALUE,
             UI_STATUS, GFX_LEFT);
        return;
    }
    int64_t age = sh->clock_known ? (int64_t)utc_minutes(sh, at) * 60 - f->first : -1;
    if (!f->first || age < 0 || age >= OS_WEATHER_HOURS * 3600) {
        gfx_icon(s, &gfx_icon_weather, GFX_FX(195), GFX_FX(50), GFX_FX(46),
                 (gfx_ink_t){UI_FOCUS, 255});
        line(s, 12, 101, say(sh, f->first ? TEXT_OLD_WEATHER : TEXT_FACE_8), 216, UI_FONT_APP,
             UI_FOCUS, GFX_LEFT);
        line(s, 12, 122, say(sh, TEXT_OPEN_WEATHER), 216, UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
        return;
    }
    int hour = (int)(age / 3600);
    snprintf(value, sizeof value, "%d°", f->hours[hour].temperature);
    gfx_number_style_t temp = {GFX_FX(39), GFX_RIGHT, false, {UI_FOCUS, 255}};
    gfx_number(s, GFX_FX(228), GFX_FX(63), value, &temp);
    for (int i = 0; i < OS_WEATHER_HOURS; i++) {
        const os_hour_t *h = &f->hours[i];
        int x = 20 + i * 40;
        int32_t utc = (int32_t)(f->first / 60) + i * 60;
        unsigned level = i < hour ? UI_SECONDARY : UI_FOCUS;
        if (i == hour)
            gfx_rect(s, x - 19, 76, 38, 59, (gfx_ink_t){UI_SHEET, 255});
        clock_text(sh, time, utc + city_offset(sh->settings.city, utc));
        line(s, x, 91, time, 40, UI_FONT_STATUS, UI_STATUS, GFX_CENTER);
        snprintf(value, sizeof value, "%d°", h->temperature);
        line(s, x, 110, value, 40, UI_FONT_ROW_FOCUS, level, GFX_CENTER);
        snprintf(value, sizeof value, "%d%%", h->rain);
        line(s, x, 128, value, 40, UI_FONT_STATUS, UI_STATUS, GFX_CENTER);
    }
}

static void quiet(const shell_t *sh, gfx_surface_t *s, int64_t at, int face, const char *notice,
                  bool bell, bool locked)
{
    if (face == SHELL_WEATHER || face == SHELL_AGENDA) {
        information(sh, s, at, face, notice, bell);
        return;
    }
    char time[9], date[64], day_month[48], left[32], letters[7][5];
    char lines[WORDS_LINES][WORDS_LINE];
    ui_city_t cities[3];
    const char *l = sh->settings.language;
    ui_face_t f = {.look = (ui_look_t)face, .twelve = !sh->settings.clock_24, .rest = WEEKEND};
    ui_home_t h = {.status = status(sh, short_date(sh, left, at)), .notice = notice, .face = &f};
    h.status.bell = bell;
    h.status.locked = locked;
    if (sh->clock_known) {
        int32_t local = local_minutes(sh, at), days = local / 1440;
        date_t d = date_of(days);
        const char *weekday = say(sh, (text_t)(TEXT_WEEKDAY_1 + d.weekday));
        f.hour = (uint8_t)(local % 1440 / 60);
        f.minute = (uint8_t)(local % 60);
        h.time = clock_text(sh, time, local);
        h.date = text_date_long(l, date, sizeof date, weekday, d.day, month_name(sh, &d));
        f.day = weekday;
        f.day_month = text_day_month(l, day_month, sizeof day_month, d.day, month_name(sh, &d));
        for (int i = 0; i < 7; i++) {
            f.letters[i] = first(letters[i], sizeof letters[i],
                                 say(sh, (text_t)(TEXT_WEEKDAY_SHORT_1 + i)), 1);
            f.dates[i] = (uint8_t)date_of(days - d.weekday + i).day;
        }
        f.today = (uint8_t)d.weekday;
        f.here = city_name(l, sh->settings.city);
        f.cities = world(sh, cities, at);
        for (int i = 0, n = words(l, f.hour, f.minute, lines); i < n; i++)
            f.words[i] = lines[i];
    }
    ui_home(s, &h);
}

/* What the system says of itself stands before how many notifications are unread. */
static const char *says_first(const shell_t *sh, char *out, size_t size, int news)
{
    const char *l = sh->settings.language;
    return sh->battery < LOW_BATTERY ? text_battery_low(l, out, size, sh->battery) :
           news ? shell_unread_text(l, out, size, news) : NULL;
}

void shell_locked(const shell_t *sh, gfx_surface_t *s, int64_t now)
{
    /* The looks with an appointment or the weather would tell of an app. */
    int face = sh->settings.face >= SHELL_WEATHER ? 0 : sh->settings.face;
    char says[64];
    gfx_clear(s, UI_BACKGROUND);
    quiet(sh, s, now, face, says_first(sh, says, sizeof says, unread(sh)), false, true);
}

void draw_quiet(const shell_t *sh, gfx_surface_t *s, int64_t at, int face, const char *notice)
{
    quiet(sh, s, at, face, notice, unread(sh) > 0, false);
}

int64_t shell_idle_clock(const shell_t *sh, gfx_surface_t *s, int64_t now)
{
    gfx_clear(s, 0);
    if (!sh->clock_known)
        return INT64_MAX;
    char time[9], date[32];
    gfx_style_t clock = ui_style(UI_FONT_CLOCK, UI_FOCUS, GFX_CENTER);
    gfx_style_t day = ui_style(UI_FONT_VALUE_STRONG, UI_STATUS, GFX_CENTER);
    clock.track = UI_TRACK_CLOCK;
    clock_text(sh, time, local_minutes(sh, now));
    gfx_text(s, 120, 80, time, strlen(time), &clock);
    short_date(sh, date, now);
    gfx_text_ellipsis(s, 120, 107, date, strlen(date), 216, &day);
    return now + MINUTE_US - (now + sh->utc) % MINUTE_US;
}

void draw_home(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    char time[9], says[64];
    if (sh->thing_count && !(sh->settings.face == SHELL_AGENDA && appointment(sh))) {
        draw_live(sh, s, scene,
                  sh->clock_known ? clock_text(sh, time, local_minutes(sh, at)) : NULL, at);
        return;
    }
    int news = unread(sh);
    const char *line = says_first(sh, says, sizeof says, news);
    if (!line && !sh->clock_known)
        line = say(sh, TEXT_SET_THE_TIME);
    /* The bell only where no words say it. */
    quiet(sh, s, at, sh->settings.face, line, news && sh->battery < LOW_BATTERY, false);
}

bool home_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (live_key(sh, key, now) || key.kind != OS_PRESS)
        return true;
    if (key.code == OS_KEY_DOWN && !sh->thing_count && sh->settings.face >= SHELL_WEATHER) {
        const char *id = sh->settings.face == SHELL_WEATHER ? "weather" : "calendar";
        for (int i = 0; i < sh->apps; i++) {
            shell_app_t a = app_of(sh, i);
            if (a.id && !strcmp(a.id, id)) {
                choose_entry(sh, i);
                return true;
            }
        }
        if (sh->config->store)
            choose_entry(sh, SHELL_TILE_STORE);
        return true;
    }
    if (key.code == OS_KEY_UP && sh->config->inbox)
        shell_open_notices(sh);
    else if (key.code == OS_KEY_ENTER || key.code == OS_KEY_RIGHT)
        go(sh, SHELL_LAUNCHER);
    else
        start_search(sh, key, false);
    return true;
}

void face_key(shell_t *sh, os_key_t key)
{
    if (key.kind != OS_PRESS)
        return;
    if (key.code == OS_KEY_LEFT || key.code == OS_KEY_RIGHT) {
        int step = key.code == OS_KEY_LEFT ? SHELL_LOOKS - 1 : 1;
        do {
            sh->trying = (uint8_t)((sh->trying + step) % SHELL_LOOKS);
        } while (sh->trying == SHELL_WEATHER && sh->config->link->no_weather);
        redraw(sh);
    } else if (key.code == OS_KEY_ENTER) {
        sh->settings.face = sh->trying;
        sh->edit = EDIT_NONE;
        change(sh);
    } else if (key.code == OS_KEY_ESC) {
        sh->edit = EDIT_NONE;
        redraw(sh);
    }
}

const char *shell_clock(const shell_t *sh, char out[9], int64_t now)
{
    return city_time(sh, out, sh->settings.city, now);
}
