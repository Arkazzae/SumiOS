/* Home: the time in one of seven looks, or beside what runs. */
#include "internal.h"

#include "ui/home.h"
#include "words.h"

enum { LOW_BATTERY = 15, LOOKS = 7, WEEKEND = 0x60 };

_Static_assert(TEXT_WEEKDAY_7 == TEXT_WEEKDAY_1 + 6 &&
                   TEXT_WEEKDAY_SHORT_7 == TEXT_WEEKDAY_SHORT_1 + 6,
               "the days are in order in en.json");
_Static_assert(TEXT_FACE_7 == TEXT_FACE_1 + 6, "the looks are in order in en.json");

/* Three cities in other zones that most people know: the first three of Tokyo, London, New York
 * and Dubai not in the zone of the device, shown from east to west. Each name fits its column in
 * every language, which test_shell checks. */
const uint8_t home_world[HOME_WORLD] = {7, 1, 3, 9};

typedef struct {
    int year, month, day; /* The month from 1. */
    int weekday;          /* 0 is Monday. */
} date_t;

/* The date of a day since 1970. */
static date_t date_of(int32_t days)
{
    int32_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int month = (int)(mp < 10 ? mp + 3 : mp - 9);
    return (date_t){(int)yoe + era * 400 + (month <= 2), month, (int)(doy - (153 * mp + 2) / 5 + 1),
                    (int)(((days + 3) % 7 + 7) % 7)};
}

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

void draw_quiet(const shell_t *sh, gfx_surface_t *s, int64_t at, int face, const char *notice)
{
    char time[9], date[64], day_month[48], left[32], letters[7][5];
    char lines[WORDS_LINES][WORDS_LINE];
    ui_city_t cities[3];
    const char *l = sh->settings.language;
    ui_face_t f = {.look = (ui_look_t)face, .twelve = !sh->settings.clock_24, .rest = WEEKEND};
    ui_home_t h = {.status = status(sh, short_date(sh, left, at)), .notice = notice, .face = &f};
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

void draw_home(shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    char time[9], low[64];
    if (sh->thing_count) {
        draw_live(sh, s, scene,
                  sh->clock_known ? clock_text(sh, time, local_minutes(sh, at)) : NULL, at);
        return;
    }
    const char *line = NULL;
    if (sh->battery < LOW_BATTERY)
        line = text_battery_low(sh->settings.language, low, sizeof low, sh->battery);
    else if (!sh->clock_known)
        line = say(sh, TEXT_SET_THE_TIME);
    draw_quiet(sh, s, at, sh->settings.face, line);
}

bool home_key(shell_t *sh, os_key_t key, int64_t now)
{
    if (volume_key(sh, key, now, true) || live_key(sh, key, now) || key.kind != OS_PRESS)
        return true;
    if (key.code == OS_KEY_ENTER || key.code == OS_KEY_RIGHT)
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
        sh->trying = (uint8_t)((sh->trying + (key.code == OS_KEY_LEFT ? LOOKS - 1 : 1)) % LOOKS);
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
