/* Weather from Open-Meteo. The arrows choose a city locally. Only Enter requests a forecast. */
#include <stdio.h>
#include <string.h>

#include "sumios.h"
#include "text.h"

static const os_place_t places[] = {
    {"Gdańsk", 54352, 18647},    {"Warszawa", 52230, 21012}, {"Kraków", 50065, 19945},
    {"Wrocław", 51108, 17038},   {"Poznań", 52407, 16925},   {"Łódź", 51759, 19456},
    {"Katowice", 50265, 19024},  {"Gdynia", 54518, 18531},   {"Szczecin", 53429, 14553},
    {"Lublin", 51247, 22568},    {"Białystok", 53133, 23165}, {"Bydgoszcz", 53123, 18008},
    {"Toruń", 53013, 18611},     {"Olsztyn", 53778, 20480},  {"Rzeszów", 50042, 21999},
    {"Zakopane", 49299, 19949},  {"London", 51507, -128},    {"Berlin", 52520, 13405},
    {"Paris", 48857, 2352},      {"Praha", 50076, 14438},    {"New York", 40713, -74006},
    {"Tokyo", 35677, 139650},
};

enum { CITIES = sizeof places / sizeof *places, SECOND = 1000000 };
enum { WHITE = 0xffffff, CLOUD = 0xe6edf5, RAIN = 0xa2d7ff, INK = 0x0b1628 };

typedef struct {
    os_forecast_t forecast;
    int city;
    bool asked, resume;
} weather_t;

static const char *say(text_t id)
{
    return text_in(os_language(), id);
}

static gfx_ink_t colour(uint32_t rgb)
{
    return (gfx_ink_t){gfx_rgb(rgb >> 16, rgb >> 8, rgb), 255};
}

static void label(gfx_surface_t *s, int x, int y, const char *text, int width, os_font_t font,
                  gfx_align_t align, unsigned rgb)
{
    gfx_style_t style = {os_font(font), align, 0, colour(rgb)};
    gfx_text_ellipsis(s, x, y, text, strlen(text), width, &style);
}

static text_t description(int code)
{
    if (code >= 95)
        return TEXT_STORM;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86)
        return TEXT_SNOW;
    if (code >= 50)
        return TEXT_RAIN;
    if (code >= 45)
        return TEXT_FOG;
    return code >= 2 ? TEXT_CLOUD : TEXT_SUN;
}

#include "coast.h"

static void select_saved(weather_t *w)
{
    for (int i = 0; i < CITIES; i++)
        if (!strcmp(places[i].name, w->forecast.place.name))
            w->city = i;
}

static void open(void *app, int64_t now)
{
    (void)now;
    weather_t *w = app;
    w->resume = w->asked = os_weather_read(&w->forecast) == OS_WEATHER_LOADING;
    select_saved(w);
}

static void close(void *app)
{
    (void)app;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    weather_t *w = app;
    if (k->kind == OS_RELEASE)
        return false;
    if (k->code == OS_KEY_LEFT || k->code == OS_KEY_RIGHT) {
        int step = k->code == OS_KEY_LEFT ? -1 : 1;
        w->city = (w->city + step + CITIES) % CITIES;
        w->resume = w->asked = false;
    } else if (k->code == OS_KEY_ENTER && k->kind == OS_PRESS) {
        if (os_weather_request(&places[w->city])) {
            w->asked = true;
            w->resume = false;
        }
    } else {
        return false;
    }
    return true;
}

/* The forecast starts on an exact UTC hour. Use the device's zone for each label, including
 * across a daylight saving change. Hide unverified hours if the clock is unset. */
static int64_t utc_now(void)
{
    os_time_t t;
    if (!os_time(&t))
        return 0;
    int year = t.year - (t.month < 3);
    int month = t.month + (t.month < 3 ? 9 : -3);
    int days = year * 365 + year / 4 - year / 100 + year / 400 + (153 * month + 2) / 5 +
               t.day - 719469;
    return ((int64_t)days * 1440 + t.hour * 60 + t.minute - t.zone) * 60 + t.second;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    weather_t *w = app;
    os_forecast_t *f = &w->forecast;
    os_weather_state_t state = os_weather_read(f);
    if (w->resume && state != OS_WEATHER_LOADING) {
        /* A download may have finished after the app was reopened. */
        w->resume = false;
        select_saved(w);
    }
    const char *city = places[w->city].name;
    bool have = f->first && !strcmp(city, f->place.name);
    bool loading = state == OS_WEATHER_LOADING;
    gfx_clear(s, colour(INK).value);
    int64_t utc = utc_now();
    bool old = have && utc && (utc < f->first || utc >= f->first + OS_WEATHER_HOURS * 3600LL);
    int at = have && utc && !old ? (int)((utc - f->first) / 3600) : 0;
    text_t kind = have ? description(f->hours[at].code) : TEXT_CLOUD;
    text_t message = !have ? TEXT_LOAD : old ? TEXT_EXPIRED : !utc ? TEXT_SAVED : kind;
    if (loading)
        message = TEXT_ONLINE;
    else if (w->asked && state != OS_WEATHER_IDLE)
        message = state == OS_WEATHER_OFFLINE ? TEXT_OFFLINE : TEXT_FAILED;
    /* Approximate solar time for the illustration, independent of the device zone. */
    int hour = ((int)(f->first / 3600) + at + 24 + places[w->city].longitude / 15000) % 24;
    bool pick = !have || old || !utc;
    coast(s, pick ? TEXT_SUN : kind, pick ? 18 : hour, w->city, pick ? 93 : 66);
    label(s, 230, 15, "Open-Meteo", 95, OS_FONT_12, GFX_RIGHT, CLOUD);
    char value[24];
    if (pick) {
        label(s, 11, 16, say(TEXT_PICK), 134, OS_FONT_12_BOLD, GFX_LEFT, CLOUD);
        snprintf(value, sizeof value, "< %s >", city);
        label(s, 10, 52, value, 145, OS_FONT_19_BOLD, GFX_LEFT, WHITE);
        if (message != TEXT_LOAD && !loading)
            label(s, 11, 74, say(message), 144, OS_FONT_14_BOLD, GFX_LEFT, WHITE);
        label(s, 11, 128, say(loading ? TEXT_ONLINE : have ? TEXT_REFRESH : TEXT_LOAD),
              220, OS_FONT_14_BOLD, GFX_LEFT, WHITE);
    } else {
        label(s, 10, 16, city, 135, OS_FONT_14_BOLD, GFX_LEFT, WHITE);
        snprintf(value, sizeof value, "%d°", f->hours[at].temperature);
        gfx_number_style_t big = {GFX_FX(48), GFX_LEFT, false, colour(WHITE)};
        gfx_number(s, GFX_FX(9), GFX_FX(60), value, &big);
        label(s, 10, 78, say(message), 140, OS_FONT_14_BOLD, GFX_LEFT, WHITE);
        for (int i = 0; i < OS_WEATHER_HOURS; i++) {
            int x = 20 + i * 40;
            const os_hour_t *h = &f->hours[i];
            int64_t stamp = f->first + i * 3600LL;
            int local = (int)((stamp / 60 + os_zone_offset(stamp)) % 1440);
            unsigned fg = i < at ? 0x8394ae : WHITE;
            if (i == at)
                gfx_rect(s, x - 19, 84, 38, 51, colour(0x243956));
            snprintf(value, sizeof value, "%02d:%02d", local / 60, local % 60);
            label(s, x, 97, value, 40, OS_FONT_12, GFX_CENTER, i < at ? fg : CLOUD);
            snprintf(value, sizeof value, "%d°", h->temperature);
            label(s, x, 114, value, 40, OS_FONT_15_BOLD, GFX_CENTER, fg);
            snprintf(value, sizeof value, "%d%%", h->rain);
            label(s, x, 130, value, 40, OS_FONT_12, GFX_CENTER, i < at ? fg : RAIN);
        }
    }
    if (loading)
        return now + SECOND / 4;
    if (!have)
        return OS_NEVER;
    /* Redraw at the minute boundary, including the instant an hour expires. */
    return now + (60 - utc % 60) * SECOND;
}

const os_app_t app_weather = {SUMIOS_API, sizeof(weather_t), open, close, key, draw};
