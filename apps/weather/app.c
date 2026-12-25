/* Weather from Open-Meteo: hours, days, air and places. Nothing is asked without Enter.
 *
 * The scene is expensive, so it is painted once for each hour, day or place. The marker on the hill
 * glides over a copy of what is under it, and in the week only the days that change width are
 * painted while they do. */
#include "../common/ui.h"
#include "../common/russian.h"
#include "cities.h"
#include "coast.h"
#include "reader.h"

enum { INK = 0x0B1628, SOFT = 0xDCE8F2, FAINT = 0xBFD0E0, BLUE = 0x4AA8F0 };
enum { SHOWN_HOURS = 24, PLACES = 8, HOUR = 3600, DAY = 86400, VERSION = 2 };
enum { HORIZON = 84, SHORE = 121, TICK = 10, POLL = 100000 };
enum { ANSWER = 8192, URL = 512 }; /* Seven places at their longest take 7,092 bytes. */

typedef enum { VIEW_HOURS, VIEW_WEEK, VIEW_AIR, VIEW_PLACES, VIEW_SEARCH } view_t;
typedef enum { NO_JOB, GET_FORECAST, GET_AIR, GET_OTHERS, GET_PLACES } job_t;
typedef enum {
    FINE,
    NONE,
    OLD,
    CLOCK_UNSET,
    CLOCK_WRONG,
    OFFLINE,
    DENIED,
    BUSY,
    FAILED,
    NOT_SAVED,
    TROUBLES
} trouble_t;

/* A place of the list with a day in steps of two hours, enough for the list itself. */
typedef struct {
    place_t place;
    uint32_t first; /* 0 for none. */
    int16_t offset, rise, set; /* Minutes. */
    int8_t temperature[STEPS];
    uint8_t code[STEPS];
    uint8_t spare[2];
} entry_t;

typedef struct {
    uint8_t version, count, spare[2];
    entry_t entry[PLACES];
} list_t;

typedef struct {
    uint32_t version;
    forecast_t forecast;
} saved_t;

_Static_assert(sizeof(list_t) + sizeof(saved_t) <= 1228, "the saved values grew beyond 1.2 KB");

/* A value on its way to `to`, as a function of time. */
typedef struct {
    float from;
    int to;
    int64_t since;
} glide_t;

/* All that the time of day decides in a view. When it changes, the view is painted again. */
typedef struct {
    int trouble, base, quarter, tomorrow, yesterday, today, age, season;
    int row[3];
} look_t;

typedef struct {
    saved_t saved; /* The whole forecast of one place. */
    list_t list;
    int shown, cursor; /* Places of the list. */
    view_t view;
    glide_t hour, day;

    job_t job;
    place_t asked, home;
    bool others_due, home_due; /* Still to be asked for: the other places, and what home shows. */
    int others_count;
    place_t others[PLACES - 1]; /* In the order of the request. */
    trouble_t trouble, air_trouble, search_trouble;

    char query[64]; /* See query_room. */
    int pick;
    bool cyrillic; /* See list_learn. */
    bool answered; /* The rows are the answer of the internet, or the wait for it. */
    int found_count;
    found_t found[FOUND];

    /* What is on the screen. */
    bool dirty;
    look_t look;
    int64_t wake; /* UTC second of the next change, 0 for not known yet. */
    int marker_x, marker_y, rows_top, rows_cursor;
    float day_at;
    uint16_t ground;
    uint16_t under[TICK * (SHORE - 97)];

    char answer[ANSWER + 1];
} weather_t;

/* --- Time --- */

/* UTC in seconds, 0 while the device does not know it. */
static int64_t utc_now(void)
{
    os_time_t t;
    if (!os_time(&t))
        return 0;
    int year = t.year - (t.month < 3);
    int month = t.month + (t.month < 3 ? 9 : -3);
    int days = year * 365 + year / 4 - year / 100 + year / 400 + (153 * month + 2) / 5 + t.day -
               719469;
    return ((int64_t)days * 1440 + t.hour * 60 + t.minute - t.zone) * 60 + t.second;
}

static int month_of(int64_t utc)
{
    int days = (int)(utc / DAY) + 719468, era = days / 146097, rest = days - era * 146097;
    int year = (rest - rest / 1460 + rest / 36524 - rest / 146096) / 365;
    int month = (5 * (rest - (365 * year + year / 4 - year / 100)) + 2) / 153;
    return month < 10 ? month + 3 : month - 9;
}

/* The date on the device, as a number. */
static int device_day(int64_t utc)
{
    return (int)((utc + os_zone_offset(utc) * 60) / DAY);
}

static void clock_text(char out[8], int64_t local)
{
    int minutes = (int)(local / 60 % 1440);
    snprintf(out, 8, "%02u:%02u", (unsigned)minutes / 60 % 24, (unsigned)minutes % 60);
}

static float glide_at(const glide_t *g, int64_t now, float close)
{
    float left = (g->from - (float)g->to) * expf(-(float)(now - g->since) / 85000.f);
    return fabsf(left) < close ? (float)g->to : (float)g->to + left;
}

static void glide_to(glide_t *g, int to, int64_t now)
{
    g->from = glide_at(g, now, .01f);
    g->since = now;
    g->to = to;
}

static void glide_set(glide_t *g, int to)
{
    *g = (glide_t){(float)to, to, 0};
}

/* --- Places and their forecasts --- */

/* Within 2 km, so that a city from the internet is the one that is there. */
static bool same_place(const place_t *a, const place_t *b)
{
    return abs(a->latitude - b->latitude) <= 20 && abs(a->longitude - b->longitude) <= 20;
}

static int find_place(const weather_t *w, const place_t *p)
{
    for (int i = 0; i < w->list.count; i++)
        if (same_place(&w->list.entry[i].place, p))
            return i;
    return -1;
}

static const place_t *shown_place(const weather_t *w)
{
    return &w->list.entry[w->shown].place;
}

static bool valid_place(const place_t *p)
{
    return p->name[0] && memchr(p->name, 0, NAME) && abs(p->latitude) <= 90000 &&
           abs(p->longitude) <= 180000 && p->land <= CITY;
}

/* Puts a place in front, with what is known of it. A ninth pushes out the last. */
static void put_first(weather_t *w, const place_t *p)
{
    list_t *l = &w->list;
    entry_t e;
    int at = find_place(w, p);
    memset(&e, 0, sizeof e);
    if (at >= 0) {
        e = l->entry[at];
    } else {
        e.place = *p;
        at = l->count < PLACES ? l->count++ : PLACES - 1;
    }
    memmove(&l->entry[1], &l->entry[0], (size_t)at * sizeof e);
    l->entry[0] = e;
    w->shown = w->cursor = 0;
}

/* The whole forecast is for one place only. */
static bool has_forecast(const weather_t *w, const place_t *p)
{
    return w->saved.forecast.first && same_place(&w->saved.forecast.place, p);
}

/* What stands in the way of showing it, FINE for nothing. */
static trouble_t standing(const weather_t *w, int64_t utc)
{
    const forecast_t *f = &w->saved.forecast;
    if (!has_forecast(w, shown_place(w)))
        return NONE;
    if (!utc)
        return CLOCK_UNSET;
    if (utc < (int64_t)f->first - HOUR)
        return CLOCK_WRONG;
    return utc >= (int64_t)f->first + (HOURS - SHOWN_HOURS + 1) * HOUR ? OLD : FINE;
}

static int hour_index(int64_t utc, uint32_t first)
{
    return utc < first ? 0 : (int)((utc - first) / HOUR);
}

static int day_index(const forecast_t *f, int64_t utc)
{
    int i = DAYS - 1;
    while (i && f->days[i].start > utc)
        i--;
    return i;
}

/* Near the poles the sun stays up or down all day. The half of the year decides. */
static sun_t sun_in(const day_t *d, int32_t latitude)
{
    if (d->rise && d->set > d->rise + 60)
        return (sun_t){(float)((int64_t)d->rise - d->start) / HOUR,
                       (float)((int64_t)d->set - d->start) / HOUR};
    int month = month_of(d->start + DAY / 2);
    bool summer = month >= 4 && month <= 9;
    return summer == (latitude > 0) ? (sun_t){0, 24} : (sun_t){-96, -96};
}

static sun_t sun_of(const forecast_t *f, int day)
{
    return sun_in(&f->days[day], f->place.latitude);
}

static float noon_of(sun_t sun)
{
    return sun.set <= sun.rise ? 12 : floorf((sun.rise + sun.set) / 2 + .5f);
}

/* --- Saved values --- */

static bool save(const weather_t *w, bool forecast)
{
    size_t size = offsetof(list_t, entry) + w->list.count * sizeof(entry_t);
    bool ok = os_save("places", &w->list, size);
    return (!forecast || os_save("forecast", &w->saved, sizeof w->saved)) && ok;
}

static bool load_places(weather_t *w)
{
    list_t *l = &w->list;
    size_t size = os_load("places", l, sizeof *l);
    if (size < offsetof(list_t, entry) || l->version != VERSION || !l->count ||
        l->count > PLACES || size != offsetof(list_t, entry) + l->count * sizeof(entry_t))
        return false;
    for (int i = 0; i < l->count; i++) {
        const entry_t *e = &l->entry[i];
        if (!valid_place(&e->place) || abs(e->offset) > 900)
            return false;
    }
    return true;
}

static bool load_forecast(weather_t *w)
{
    const forecast_t *f = &w->saved.forecast;
    if (os_load("forecast", &w->saved, sizeof w->saved) != sizeof w->saved ||
        w->saved.version != VERSION || !valid_place(&f->place) || !f->first ||
        abs(f->offset) > 54000)
        return false;
    for (int i = 1; i < DAYS; i++)
        if (f->days[i].start < f->days[i - 1].start + 82800u ||
            f->days[i].start > f->days[i - 1].start + 90000u)
            return false;
    return f->first + INT64_C(3600) > f->days[0].start && f->first < f->days[1].start;
}

/* --- Requests, one at a time --- */

static trouble_t ask(weather_t *w, job_t job, const char *url)
{
    int r = os_http(&(os_http_t){.method = "GET", .url = url, .limit = ANSWER});
    w->job = r == OS_PENDING ? job : NO_JOB;
    return r == OS_PENDING ? FINE : r == OS_OFFLINE ? OFFLINE : r == OS_DENIED ? DENIED : FAILED;
}

static void drop_job(weather_t *w)
{
    if (w->job)
        os_cancel();
    w->job = NO_JOB;
    w->others_due = false;
}

static void degrees_url(char out[12], int32_t milli)
{
    unsigned v = (unsigned)abs(milli);
    snprintf(out, 12, "%s%u.%03u", milli < 0 ? "-" : "", v / 1000 % 1000, v % 1000);
}

static trouble_t ask_for(weather_t *w, job_t job, const place_t *p, int count, const char *before,
                         const char *after)
{
    char url[URL + 1], north[12 * (PLACES - 1)] = "", east[sizeof north] = "", one[12];
    for (int i = 0; i < count; i++) {
        degrees_url(one, p[i].latitude);
        strcat(strcat(north, i ? "," : ""), one);
        degrees_url(one, p[i].longitude);
        strcat(strcat(east, i ? "," : ""), one);
    }
    snprintf(url, sizeof url, "%s?latitude=%s&longitude=%s&%s&timeformat=unixtime&timezone=auto",
             before, north, east, after);
    return ask(w, job, url);
}

static void ask_forecast(weather_t *w)
{
    const place_t *p = shown_place(w);
    if ((w->job == GET_FORECAST || w->job == GET_AIR) && same_place(&w->asked, p))
        return;
    drop_job(w);
    w->asked = *p;
    w->air_trouble = FINE;
    w->trouble = ask_for(
        w, GET_FORECAST, &w->asked, 1, "https://api.open-meteo.com/v1/forecast",
        "hourly=temperature_2m,apparent_temperature,precipitation_probability,weather_code,"
        "wind_speed_10m&daily=weather_code,temperature_2m_max,temperature_2m_min,"
        "precipitation_probability_max,wind_speed_10m_max,sunrise,sunset&forecast_hours=48&"
        "forecast_days=7");
    w->dirty = true;
}

static void ask_air(weather_t *w)
{
    w->air_trouble = ask_for(
        w, GET_AIR, &w->asked, 1, "https://air-quality-api.open-meteo.com/v1/air-quality",
        "current=european_aqi,pm2_5,pm10,nitrogen_dioxide,ozone,alder_pollen,birch_pollen,"
        "grass_pollen,mugwort_pollen,ragweed_pollen,olive_pollen");
}

/* A row of the list needs new hours when it has none for now, or when its first is 2 hours old. */
static bool row_due(const weather_t *w, const entry_t *e)
{
    const forecast_t *f = &w->saved.forecast;
    int64_t now = f->stamp ? f->stamp : f->first; /* The service knows it even without a clock. */
    return !e->first || now - e->first >= 2 * HOUR || now < (int64_t)e->first - HOUR;
}

/* All places of the list but the one just downloaded, in one request, when a row needs it. */
static void ask_others(weather_t *w)
{
    bool due = false;
    w->others_count = 0;
    for (int i = 0; i < w->list.count; i++) {
        const entry_t *e = &w->list.entry[i];
        if (same_place(&e->place, &w->asked) || w->others_count == PLACES - 1)
            continue;
        w->others[w->others_count++] = e->place;
        due |= row_due(w, e);
    }
    if (due)
        ask_for(w, GET_OTHERS, w->others, w->others_count, "https://api.open-meteo.com/v1/forecast",
                "hourly=temperature_2m,weather_code&daily=sunrise,sunset&forecast_hours=24&"
                "forecast_days=1");
    w->dirty |= w->view == VIEW_PLACES;
}

static void ask_places(weather_t *w)
{
    static const char hex[] = "0123456789ABCDEF";
    char name[3 * sizeof w->query], url[320], *out = name;
    for (const char *p = w->query; *p; p++) {
        unsigned c = (unsigned char)*p, low = c | 32;
        if (low >= 'a' && low <= 'z') {
            *out++ = (char)c;
        } else {
            *out++ = '%';
            *out++ = hex[c >> 4];
            *out++ = hex[c & 15];
        }
    }
    *out = 0;
    drop_job(w);
    snprintf(url, sizeof url,
             "https://geocoding-api.open-meteo.com/v1/search?name=%s&count=4&language=%.2s"
             "&format=json",
             name, os_language());
    w->answered = true;
    w->found_count = w->pick = 0;
    w->search_trouble = ask(w, GET_PLACES, url);
    w->dirty = true;
}

/* Keeps the hours of a place for its row, unless the place has left the list. */
static void put_row(weather_t *w, const place_t *p, const row_t *r)
{
    int at = find_place(w, p);
    if (at < 0)
        return;
    entry_t *e = &w->list.entry[at];
    sun_t sun = sun_in(&r->day, p->latitude);
    e->first = r->first;
    e->offset = (int16_t)(r->offset / 60);
    e->rise = (int16_t)(sun.rise * 60);
    e->set = (int16_t)(sun.set * 60);
    memcpy(e->temperature, r->temperature, sizeof e->temperature);
    memcpy(e->code, r->code, sizeof e->code);
}

/* Whether this works is not said anywhere: the rows keep what they have. */
static void take_others(weather_t *w, size_t size)
{
    row_t rows[PLACES - 1];
    if (!read_rows(w->answer, size, w->others_count, rows))
        return;
    for (int i = 0; i < w->others_count; i++)
        put_row(w, &w->others[i], &rows[i]);
    save(w, false);
}

static void take_forecast(weather_t *w, size_t size, int64_t utc)
{
    forecast_t f, *kept = &w->saved.forecast;
    memset(&f, 0, sizeof f);
    if (!read_forecast(w->answer, size, &f)) {
        w->trouble = FAILED;
        return;
    }
    f.place = w->asked;
    if (has_forecast(w, &f.place))
        f.air = kept->air;
    /* The service knows the time. A clock that differs by hours gives no time of download. */
    if (utc >= (int64_t)f.first - HOUR && utc < (int64_t)f.first + 2 * HOUR)
        f.stamp = (uint32_t)utc;
    else if (utc)
        w->trouble = CLOCK_WRONG;
    *kept = f;

    row_t row = {.first = f.first, .offset = f.offset, .day = f.days[day_index(&f, f.first)]};
    for (int i = 0; i < STEPS; i++) {
        row.temperature[i] = f.hours[2 * i].temperature;
        row.code[i] = f.hours[2 * i].code;
    }
    put_row(w, &f.place, &row);
    if (!save(w, true) && !w->trouble)
        w->trouble = NOT_SAVED;
    w->home = w->asked;
    w->others_due = w->home_due = true;
    ask_air(w);
}

/* Takes the answer when it is there. */
static void poll(weather_t *w, int64_t utc)
{
    if (w->job) {
        os_http_meta_t meta = {0};
        int n = os_http_read(w->answer, ANSWER, &meta);
        if (n == OS_PENDING)
            return;
        job_t job = w->job;
        w->job = NO_JOB;
        w->dirty |= job != GET_OTHERS || w->view == VIEW_PLACES;
        trouble_t t = n == OS_OFFLINE      ? OFFLINE
                      : n == OS_DENIED     ? DENIED
                      : n < 0              ? FAILED
                      : meta.status == 429 ? BUSY
                      : meta.status != 200 ? FAILED
                                           : FINE;
        w->answer[n > 0 ? n : 0] = 0;
        if (job == GET_FORECAST) {
            w->trouble = t;
            if (!t)
                take_forecast(w, (size_t)n, utc);
        } else if (job == GET_AIR) {
            air_t air;
            memset(&air, 0, sizeof air);
            if (!t && !read_air(w->answer, (size_t)n, &air))
                t = FAILED;
            if (!t) {
                w->saved.forecast.air = air;
                if (!save(w, true) && !w->trouble)
                    w->trouble = NOT_SAVED;
            }
            w->air_trouble = t;
        } else if (job == GET_OTHERS) {
            if (!t)
                take_others(w, (size_t)n);
        } else {
            int count = t ? 0 : read_places(w->answer, (size_t)n, w->found);
            w->search_trouble = count < 0 ? FAILED : t;
            w->found_count = count < 0 ? 0 : count;
        }
    }
    if (!w->job && w->others_due) {
        trouble_t t = w->air_trouble;
        w->others_due = false;
        if (t != OFFLINE && t != DENIED && t != BUSY)
            ask_others(w);
    }
    if (!w->job && w->home_due) {
        /* Home keeps six hours of its own. Whether that works does not matter here. */
        os_place_t p = {.latitude = w->home.latitude, .longitude = w->home.longitude};
        memcpy(p.name, w->home.name, sizeof p.name);
        w->home_due = false;
        os_weather_request(&p);
    }
}

/* --- What the time decides --- */

/* Temperature and weather of a row in the list. False when nothing is known for now. */
static bool row_now(const weather_t *w, int row, int64_t utc, int *temperature, scene_t *c)
{
    const entry_t *e = &w->list.entry[row];
    const forecast_t *f = &w->saved.forecast;
    int seconds = (int)((utc + (e->first ? e->offset * 60 : e->place.longitude * 6 / 25)) % DAY);
    c->land = e->place.land;
    c->hour = (float)((seconds + 450) / 900) / 4;
    c->sun = e->first ? (sun_t){(float)e->rise / 60, (float)e->set / 60} : (sun_t){6, 18};
    c->kind = SUN;
    bool whole = has_forecast(w, &e->place);
    int64_t first = whole ? f->first : e->first;
    if (!utc || !first || utc < first - HOUR ||
        utc >= first + (whole ? HOURS : 2 * STEPS) * HOUR)
        return false;
    int i = hour_index(utc, (uint32_t)first);
    *temperature = whole ? f->hours[i].temperature : e->temperature[i / 2];
    c->kind = kind_of(whole ? f->hours[i].code : e->code[i / 2]);
    return true;
}

static int places_top(const weather_t *w)
{
    int top = w->cursor - 1, most = w->list.count - 3;
    return top > most ? (most > 0 ? most : 0) : top > 0 ? top : 0;
}

static bool air_fits(const weather_t *w, int64_t utc)
{
    int64_t time = w->saved.forecast.air.time;
    return time && utc >= time - 2 * HOUR && utc < time + 25 * HOUR;
}

static look_t look_at(const weather_t *w, int64_t utc, int stamp_day)
{
    const forecast_t *f = &w->saved.forecast;
    look_t l;
    memset(&l, 0, sizeof l);
    if (w->view == VIEW_SEARCH)
        return l;
    if (w->view == VIEW_PLACES) {
        for (int i = 0, top = places_top(w); i < 3 && top + i < w->list.count; i++) {
            scene_t c;
            int t = 0;
            bool known = row_now(w, top + i, utc, &t, &c);
            l.row[i] = (known ? (t + 128) * 16 + (int)c.kind + 1 : 0) * 128 + (int)(c.hour * 4);
        }
        return l;
    }
    l.trouble = (int)standing(w, utc);
    if (l.trouble)
        return l;
    l.today = day_index(f, utc);
    if (w->view == VIEW_WEEK)
        return l;
    if (w->view == VIEW_AIR) {
        if (!air_fits(w, utc)) {
            l.age = -1;
        } else {
            int64_t old = utc - f->air.time;
            l.age = old >= 3 * HOUR;
            l.yesterday = l.age && device_day(utc) != stamp_day;
            l.season = month_of(utc) >= 9 || month_of(utc) == 1;
        }
        return l;
    }
    l.base = hour_index(utc, f->first);
    if (w->hour.to) {
        l.tomorrow = day_index(f, f->first + (int64_t)(l.base + w->hour.to) * HOUR) > l.today;
    } else {
        int64_t since = utc - f->days[l.today].start;
        l.quarter = since < 0 ? 0 : (int)((since + 450) / 900);
        l.yesterday = f->stamp && device_day(utc) > stamp_day;
    }
    return l;
}

static int64_t stamp_shown(const weather_t *w)
{
    const forecast_t *f = &w->saved.forecast;
    return w->view == VIEW_AIR ? f->air.time : f->stamp;
}

static look_t look_now(const weather_t *w, int64_t utc)
{
    return look_at(w, utc, device_day(stamp_shown(w)));
}

/* The next minute that changes the view, or 0. */
static int64_t next_change(const weather_t *w, int64_t utc)
{
    int day = device_day(stamp_shown(w));
    for (int64_t t = utc - utc % 60 + 60; utc && t < utc + 50 * HOUR; t += 60) {
        look_t l = look_at(w, t, day);
        if (memcmp(&l, &w->look, sizeof l))
            return t;
    }
    return 0;
}

/* --- Painting --- */

static void shade(gfx_surface_t *s, int x, int y, int w, int h, unsigned colour, int alpha)
{
    gfx_rect(s, x, y, w, h, (gfx_ink_t){rgb(colour), (uint8_t)alpha});
}

/* Lays a colour over the first `n` pixels of a row, each with its own cover. The mix of gfx has 33
 * steps, which show as stripes in a wide gradient. This one rounds each pixel of a square of 4 x 4
 * up or down in its turn, so that no edge is left to see. */
static void veil(gfx_surface_t *s, int y, int n, const uint8_t *cover, unsigned colour)
{
    static const uint8_t order[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    unsigned r = (colour >> 16) * 7967, g = (colour >> 8 & 255) * 16191, b = (colour & 255) * 7967;
    uint16_t *p = (uint16_t *)s->pixels + y * GFX_W;
    for (int x = 0; x < n; x++) {
        unsigned a = cover[x] + 1u, k = (256 - a) << 8, v = p[x];
        unsigned up = order[y & 3][x & 3] * 4096u + 2048;
        p[x] = (uint16_t)(((v >> 11) * k + r * a / 256 + up) >> 16 << 11 |
                          ((v >> 5 & 63) * k + g * a / 256 + up) >> 16 << 5 |
                          ((v & 31) * k + b * a / 256 + up) >> 16);
    }
    gfx_surface_dirty(s, 0, n);
}

/* The largest of the fonts in which the text fits. */
static void fitted(gfx_surface_t *s, int x, int y, const char *t, os_font_t font, unsigned colour,
                   int room)
{
    static const os_font_t smaller[] = {[Title] = Medium, [Medium] = RowB, [RowB] = SmallB,
                                        [SmallB] = CaptionB, [Small] = Caption};
    while (font > CaptionB && width(t, font) > room)
        font = smaller[font];
    label(s, x, y, t, font, colour, GFX_LEFT, room);
}

static const char *percent(void)
{
    return in_russian() ? "\u00A0%" : "%";
}

static void degrees(char out[12], int t)
{
    snprintf(out, 12, "%s%d°", t < 0 ? "−" : "", abs(t) % 1000);
}

/* A large number, smaller when there is not enough room. */
static void number(gfx_surface_t *s, int x, int y, const char *t, int size, int room,
                   gfx_align_t align, int alpha)
{
    while (size > 20 && gfx_number_width(t, GFX_FX(size), false) > GFX_FX(room))
        size -= 2;
    gfx_number_style_t style = {GFX_FX(size), align, false, {0xFFFF, (uint8_t)alpha}};
    gfx_number(s, GFX_FX(x), GFX_FX(y), t, &style);
}

static const char *kind_name(kind_t kind)
{
    static const text_t names[KINDS] = {TEXT_CLEAR, TEXT_CLOUD, TEXT_RAIN,
                                        TEXT_SNOW,  TEXT_STORM, TEXT_FOG};
    return text_in(os_language(), names[kind]);
}

typedef struct {
    text_t title, hint, action;
} words_t;

static const words_t *trouble_words(trouble_t t)
{
    static const words_t words[TROUBLES] = {
        [NONE] = {TEXT_NONE, TEXT_LANGUAGE, TEXT_GET_FORECAST},
        [OLD] = {TEXT_OLD, TEXT_LANGUAGE, TEXT_GET_FORECAST},
        [CLOCK_UNSET] = {TEXT_CLOCK_UNSET, TEXT_CLOCK_HINT, TEXT_GET_FORECAST},
        [CLOCK_WRONG] = {TEXT_CLOCK_WRONG, TEXT_CLOCK_HINT, TEXT_GET_FORECAST},
        [OFFLINE] = {TEXT_OFFLINE, TEXT_OFFLINE_HINT, TEXT_AGAIN},
        [DENIED] = {TEXT_DENIED, TEXT_DENIED_HINT, TEXT_AGAIN},
        [BUSY] = {TEXT_BUSY, TEXT_BUSY_HINT, TEXT_AGAIN},
        [FAILED] = {TEXT_FAILED, TEXT_FAILED_HINT, TEXT_AGAIN},
        [NOT_SAVED] = {TEXT_NOT_SAVED, TEXT_LANGUAGE, TEXT_AGAIN},
    };
    return &words[t];
}

static bool downloading(const weather_t *w)
{
    return w->job == GET_FORECAST || w->job == GET_AIR;
}

/* A sentence in place of a view without a forecast. */
static void paint_trouble(const weather_t *w, gfx_surface_t *s, trouble_t standing)
{
    const char *language = os_language();
    const place_t *p = shown_place(w);
    coast(s, &(scene_t){SUN, 17.7f, {6, 18}, p->land, 100, 0, INK, .5f});
    label(s, 11, 17, p->name, SmallB, WHITE, GFX_LEFT, 218);
    if (w->job == GET_FORECAST) {
        fitted(s, 11, 48, T(LOADING_FORECAST), Medium, WHITE, 218);
        return;
    }
    const words_t *t = trouble_words(w->trouble ? w->trouble : standing);
    const char *title = text_in(language, t->title);
    size_t first = line_bytes(title, Medium, 218);
    int y = title[first] ? 40 : 48;
    const gfx_style_t style = {os_font(Medium), GFX_LEFT, 0, ink(WHITE)};
    gfx_text(s, 11, y, title, first, &style);
    if (title[first])
        fitted(s, 11, y += 20, line_next(title, first), Medium, WHITE, 218);
    if (t->hint != TEXT_LANGUAGE) {
        enum { ROOM = 179 }; /* The lighthouse stands to the right. */
        const char *hint = text_in(language, t->hint);
        size_t n = width(hint, Caption) > ROOM ? line_bytes(hint, Small, ROOM) : strlen(hint);
        const gfx_style_t small = {os_font(Small), GFX_LEFT, 0, ink(SOFT)};
        if (hint[n]) {
            gfx_text(s, 11, y + 20, hint, n, &small);
            hint = line_next(hint, n);
            y += 16;
        }
        fitted(s, 11, y + 20, hint, Small, SOFT, ROOM);
    }
    label(s, 11, 126, text_in(language, t->action), CaptionB, WHITE, GFX_LEFT, 218);
}

/* The hill: the temperature of 24 hours. */
typedef struct {
    const hour_t *hours;
    int low, high;
} hill_t;

static hill_t hill_of(const weather_t *w)
{
    hill_t h = {&w->saved.forecast.hours[w->look.base], 127, -128};
    for (int i = 0; i < SHOWN_HOURS; i++) {
        int t = h.hours[i].temperature;
        h.low = t < h.low ? t : h.low;
        h.high = t > h.high ? t : h.high;
    }
    return h;
}

static float smooth(float at, int *i)
{
    at = at < 0 ? 0 : at > SHOWN_HOURS - 1.001f ? SHOWN_HOURS - 1.001f : at;
    *i = (int)at;
    at -= (float)*i;
    return at * at * (3 - 2 * at);
}

/* Row of the hill at an hour. */
static int hill_row(const hill_t *h, float at)
{
    int i, range = h->high > h->low ? h->high - h->low : 1;
    float k = smooth(at, &i), a = h->hours[i].temperature, b = h->hours[i + 1].temperature;
    return (int)(116.5f - (a + (b - a) * k - (float)h->low) / (float)range * 14);
}

/* Written straight into the surface: a call for each part of each column would cost more than the
 * pixels. */
static void paint_hill(const weather_t *w, gfx_surface_t *s)
{
    hill_t hill = hill_of(w);
    uint16_t blue = rgb(BLUE), *pixels = s->pixels;
    for (int x = 0; x < GFX_W; x++) {
        float at = (float)(x - 5) / TICK;
        int i, y = hill_row(&hill, at);
        float k = smooth(at, &i), a = hill.hours[i].rain, b = hill.hours[i + 1].rain;
        a = a > 100 ? 0 : a;
        b = b > 100 ? 0 : b;
        uint16_t wet = gfx_mix565(w->ground, blue, (uint8_t)((a + (b - a) * k) * 2.295f));
        uint16_t *p = pixels + y * GFX_W + x;
        *p = gfx_mix565(wet, 0xFFFF, 217);
        for (int row = y + 1; row < GFX_ROWS; row++)
            *(p += GFX_W) = row < SHORE ? wet : w->ground;
    }
    gfx_surface_dirty(s, 0, GFX_W);
}

static bool tick_seen(int hour, int marker)
{
    int middle = marker < 20 ? 20 : marker > 216 ? 216 : marker;
    return abs(5 + hour * TICK - middle) > 32;
}

/* The middle of the text below the marker, which stays on the screen. */
static int chosen_place(int marker, const char *chosen)
{
    int half = (width(chosen, CaptionB) + 3) / 2, first = half > 20 ? half : 20;
    return marker < first ? first : marker > 216 ? 216 : marker;
}

/* The hours under the hill, within the clip. */
static void paint_ticks(const weather_t *w, gfx_surface_t *s, int marker, const char *chosen)
{
    const forecast_t *f = &w->saved.forecast;
    for (int i = 0; i < SHOWN_HOURS - 1; i++) {
        char text[8];
        clock_text(text, (int64_t)f->first + (w->look.base + i) * HOUR + f->offset);
        if ((text[0] * 10 + text[1] - '0' * 11) % 6 || !tick_seen(i, marker))
            continue;
        text[2] = 0;
        label(s, 5 + i * TICK, 132, text, Caption, FAINT, GFX_CENTER, 40);
    }
    label(s, chosen_place(marker, chosen), 132, chosen, CaptionB, WHITE, GFX_CENTER, 60);
}

static const char *chosen_hour(const weather_t *w, char text[8])
{
    const forecast_t *f = &w->saved.forecast;
    if (!w->hour.to)
        return T(NOW);
    clock_text(text, (int64_t)f->first + (w->look.base + w->hour.to) * HOUR + f->offset);
    return text;
}

enum { UNDER_TOP = 97, UNDER_H = SHORE - UNDER_TOP };

static void copy_under(weather_t *w, gfx_surface_t *s, bool back)
{
    int left = w->marker_x - 4;
    for (int y = 0; y < UNDER_H; y++) {
        uint16_t *p = (uint16_t *)s->pixels + (UNDER_TOP + y) * GFX_W + left;
        uint16_t *kept = w->under + y * TICK;
        memcpy(back ? p : kept, back ? kept : p, TICK * sizeof *p);
    }
    if (back)
        gfx_surface_dirty(s, left, left + TICK);
}

static void put_marker(weather_t *w, gfx_surface_t *s, float at)
{
    hill_t hill = hill_of(w);
    int x = (int)(5.5f + at * TICK), y = hill_row(&hill, at);
    w->marker_x = x;
    w->marker_y = y;
    copy_under(w, s, false);
    gfx_rect(s, x, y, 1, SHORE - y, (gfx_ink_t){0xFFFF, 255});
    gfx_circle(s, GFX_FX(x) + 128, GFX_FX(y), GFX_FX(4), (gfx_ink_t){0xFFFF, 255});
    gfx_circle(s, GFX_FX(x) + 128, GFX_FX(y), GFX_FX(2), (gfx_ink_t){w->ground, 255});
}

/* One picture of the glide: a few columns around the marker. */
static void move_marker(weather_t *w, gfx_surface_t *s, float at)
{
    hill_t hill = hill_of(w);
    int was = w->marker_x, is = (int)(5.5f + at * TICK);
    if (was == is && w->marker_y == hill_row(&hill, at))
        return;
    copy_under(w, s, true);
    put_marker(w, s, at);
    if (was == is)
        return;
    char text[8];
    const char *chosen = chosen_hour(w, text);
    int half = width(chosen, CaptionB) / 2 + 2;
    int left = was < is ? was : is, right = was < is ? is : was;
    left = chosen_place(left, chosen) - half;
    right = chosen_place(right, chosen) + half;
    for (int i = 0; i < SHOWN_HOURS - 1; i++) {
        int x = 5 + i * TICK;
        if (tick_seen(i, was) != tick_seen(i, is)) {
            left = x - 9 < left ? x - 9 : left;
            right = x + 9 > right ? x + 9 : right;
        }
    }
    gfx_surface_clip(s, &(gfx_rect_t){(int16_t)left, SHORE, (int16_t)(right - left),
                                      GFX_ROWS - SHORE});
    gfx_clear(s, w->ground);
    paint_ticks(w, s, is, chosen);
    gfx_surface_clip(s, NULL);
}

/* Rain, snow or a storm falls in an hour when its weather code says so, whatever the chance. The
 * heading names the first of the 24 hours on the hill in which that begins, or while it falls the
 * first in which it is over or turns into another of the three. */
static void heading(const weather_t *w, char *out, size_t size)
{
    const forecast_t *f = &w->saved.forecast;
    const hour_t *h = &f->hours[w->look.base];
    const char *language = os_language();
    kind_t now = kind_of(h[0].code);
    bool falls = now == RAIN || now == SNOW || now == STORM;
    for (int i = 1; i < SHOWN_HOURS; i++) {
        kind_t then = kind_of(h[i].code);
        char time[8];
        if (falls ? then == now : then != RAIN && then != SNOW && then != STORM)
            continue;
        clock_text(time, (int64_t)f->first + (w->look.base + i) * HOUR + f->offset);
        kind_t named = falls ? now : then;
        (named == RAIN   ? falls ? text_rain_until : text_rain_from
         : named == SNOW ? falls ? text_snow_until : text_snow_from
         : falls         ? text_storm_until
                         : text_storm_from)(language, out, size, time);
        return;
    }
    snprintf(out, size, "%s", kind_name(now));
}

static void paint_hours(weather_t *w, gfx_surface_t *s, int64_t now)
{
    const forecast_t *f = &w->saved.forecast;
    const char *language = os_language();
    int chosen = w->hour.to, i = w->look.base + chosen;
    const hour_t *h = &f->hours[i];
    int64_t time = (int64_t)f->first + i * HOUR;
    int day = chosen ? day_index(f, time) : w->look.today;
    scene_t c = {kind_of(h->code), (float)(time - f->days[day].start) / HOUR, sun_of(f, day),
                 f->place.land, HORIZON, 0, 0, 0};
    if (!chosen)
        c.hour = (float)w->look.quarter / 4;
    coast(s, &c);

    /* Keep the texts legible even over bright clouds. */
    uint8_t cover[GFX_W];
    for (int y = 0; y < 100; y++) {
        int above = y < 26 ? (26 - y) * 255 / 52 : 0;
        for (int x = 0; x < GFX_W; x++) {
            int left = x < 70 ? 120 : x < 150 ? (150 - x) * 3 / 2 : 0;
            cover[x] = (uint8_t)(above + left - above * left / 255);
        }
        veil(s, y, above ? GFX_W : 150, cover, INK);
    }
    w->ground = pixel(blend(palette(&c).tone[LAND], INK, .55f));
    paint_hill(w, s);

    char text[64], value[12];
    const char *corner = text;
    if (downloading(w)) {
        corner = T(LOADING);
    } else if (chosen) {
        corner = w->look.tomorrow ? T(TOMORROW) : T(TODAY);
    } else if (f->stamp) {
        clock_text(value, (int64_t)f->stamp + os_zone_offset(f->stamp) * 60);
        (w->look.yesterday ? text_source_yesterday : text_source)(language, text, sizeof text,
                                                                  value);
    } else {
        corner = "Open-Meteo";
    }
    int taken = R(229, 17, corner, Caption, WHITE);
    label(s, 11, 17, f->place.name, SmallB, WHITE, GFX_LEFT, 229 - taken - 6 - 11);
    degrees(value, h->temperature);
    number(s, 9, 63, value, 52, 140, GFX_LEFT, 255);
    if (!chosen)
        heading(w, text, sizeof text);
    else if (h->rain >= 15 && h->rain <= 100)
        snprintf(text, sizeof text, "%s %d%s", kind_name(c.kind), h->rain, percent());
    else
        snprintf(text, sizeof text, "%s", kind_name(c.kind));
    L(11, 81, text, SmallB, WHITE);
    text[0] = 0;
    if (w->trouble && !chosen) {
        snprintf(text, sizeof text, "%s", text_in(language, trouble_words(w->trouble)->title));
    } else if (chosen) {
        if (h->wind != NO_BYTE)
            text_wind_hour(language, text, sizeof text, h->wind);
    } else if (h->feels != NO_FEEL) {
        degrees(value, h->feels);
        text_feels(language, text, sizeof text, value);
    }
    L(11, 96, text, Caption, SOFT);

    float at = glide_at(&w->hour, now, .04f);
    put_marker(w, s, at);
    paint_ticks(w, s, w->marker_x, chosen_hour(w, value));
}

/* --- The week --- */

static int week_days(const weather_t *w)
{
    return DAYS - w->look.today;
}

/* Where a day begins. All are narrow but the chosen one, which takes what is left. */
static int day_left(const weather_t *w, int i, float at)
{
    int n = week_days(w);
    float narrow = n > 1 ? (float)(GFX_W - 78) / (float)(n - 1) : 0, left = narrow * (float)i;
    float over = (float)i - at; /* How much of the wide one is to the left. */
    left += (78 - narrow) * (over < 0 ? 0 : over > 1 ? 1 : over);
    return i == n ? GFX_W : (int)(left + .5f);
}

/* The columns x0 to x1, which are whole days. */
static void paint_week(const weather_t *w, gfx_surface_t *s, float at, int x0, int x1)
{
    const forecast_t *f = &w->saved.forecast;
    const char *language = os_language();
    const day_t *days = &f->days[w->look.today];
    int n = week_days(w), low = 127, high = -128;
    char text[48], value[12];
    for (int i = 0; i < n; i++) {
        low = days[i].low < low ? days[i].low : low;
        high = days[i].high > high ? days[i].high : high;
    }
    /* Two digits and a minus leave no room for the degree sign, and then no day has one. */
    degrees(value, low);
    bool bare = n > 1 && width(value, CaptionB) >= (GFX_W - 78) / (n - 1);
    float scale = 58.f / (float)(high > low ? high - low : 1);
    for (int i = 0; i < n; i++) {
        const day_t *d = &days[i];
        int x = day_left(w, i, at), end = day_left(w, i + 1, at), middle = (x + end) / 2;
        float on = 1 - fabsf((float)i - at);
        on = on < 0 ? 0 : on;
        if (x < x0 || end > x1)
            continue;
        int name = (int)(((int64_t)d->start + f->offset + DAY / 2) / DAY + 3) % 7;
        sun_t sun = sun_of(f, w->look.today + i);
        gfx_surface_clip(s, &(gfx_rect_t){(int16_t)x, 0, (int16_t)(end - x), GFX_ROWS});
        /* The narrow ones are darker. The wide one has some ink over it, for its texts. */
        float over = .48f - .34f * on;
        unsigned tint = 0;
        if (on >= .5f) {
            over = 1 - (1 - over) * .72f;
            tint = blend(0, INK, .28f / over);
        }
        coast(s, &(scene_t){kind_of(d->code), noon_of(sun), sun, SEA, 100, 0, tint, over});
        if (on < .5f) {
            int top = (int)(44.5f + (float)(high - d->high) * scale);
            int bottom = (int)(44.5f + (float)(high - d->low) * scale);
            bottom = bottom < top + 4 ? top + 4 : bottom;
            label(s, middle, 17, text_in(language, (text_t)(TEXT_MONDAY_SHORT + name)), CaptionB,
                  WHITE, GFX_CENTER, 40);
            box(s, middle - 2, top, 4, bottom - top, 2, WHITE);
            degrees(value, d->high);
            if (bare)
                *strstr(value, "°") = 0;
            label(s, middle, top - 5, value, CaptionB, WHITE, GFX_CENTER, 40);
            degrees(value, d->low);
            if (bare)
                *strstr(value, "°") = 0;
            label(s, middle, bottom + 14, value, Caption, WHITE, GFX_CENTER, 40);
        } else {
            int left = x + 8, room = 78 - 8;
            const char *long_name = text_in(language, (text_t)(TEXT_MONDAY + name));
            if (!i)
                long_name = T(THIS_DAY);
            label(s, left, 17, long_name, width(long_name, CaptionB) > room ? Caption : CaptionB,
                  WHITE, GFX_LEFT, room);
            degrees(value, d->high);
            number(s, left - 1, 52, value, 36, room, GFX_LEFT, 255);
            degrees(value, d->low);
            text_night(language, text, sizeof text, value);
            label(s, left, 70, text, width(text, Small) > room ? Caption : Small, WHITE, GFX_LEFT,
                  room);
            label(s, left, 95, kind_name(kind_of(d->code)), CaptionB, WHITE, GFX_LEFT, room);
            text[0] = 0;
            if (d->rain && d->rain <= 100)
                text_chance(language, text, sizeof text, d->rain);
            if (width(text, Caption) > room)
                snprintf(text, sizeof text, "%d%s", d->rain, percent());
            if (!d->rain)
                snprintf(text, sizeof text, "%s", T(DRY));
            label(s, left, 110, text, Caption, WHITE, GFX_LEFT, room);
            text[0] = 0;
            if (d->wind != NO_BYTE)
                text_wind_day(language, text, sizeof text, d->wind);
            label(s, left, 125, text, Caption, WHITE, GFX_LEFT, room);
        }
        if (i)
            shade(s, x, 0, 1, GFX_ROWS, INK, 140);
        if (w->trouble || downloading(w)) {
            gfx_surface_clip(s, &(gfx_rect_t){(int16_t)x, 0, (int16_t)(end - x), GFX_ROWS});
            fill(s, 0, 116, GFX_W, GFX_ROWS - 116, INK);
            label(s, 8, 129,
                  w->trouble ? text_in(language, trouble_words(w->trouble)->title) : T(LOADING),
                  CaptionB, WHITE, GFX_LEFT, 224);
        }
    }
    gfx_surface_clip(s, NULL);
}

/* One picture of the change of width. Only the days that are wide in it or in the last one. */
static void move_day(weather_t *w, gfx_surface_t *s, float at)
{
    float from = at < w->day_at ? at : w->day_at, to = at < w->day_at ? w->day_at : at;
    int first = (int)floorf(from), last = (int)ceilf(to), n = week_days(w);
    last = last >= n ? n - 1 : last;
    bool moved = false;
    for (int i = first; i <= last + 1 && i <= n; i++)
        moved |= day_left(w, i, at) != day_left(w, i, w->day_at);
    if (!moved && at != (float)w->day.to)
        return;
    paint_week(w, s, at, day_left(w, first, at), day_left(w, last + 1, at));
    w->day_at = at;
}

/* --- Air --- */

/* 0 for none to 4 for very high. The README names the sources of the limits. */
static int pollen_level(int kind, int grains)
{
    static const uint16_t limits[POLLEN][4] = {{1, 11, 70, 300}, {1, 20, 50, 150}, {1, 6, 15, 50},
                                               {1, 11, 70, 250}, {1, 51, 201, 0},  {1, 6, 11, 40}};
    int level = 0;
    for (int i = 0; i < 4 && grains != NO_VALUE; i++)
        level += limits[kind][i] && grains >= limits[kind][i];
    return level;
}

static void paint_pollen(gfx_surface_t *s, const air_t *a, bool season)
{
    int level[POLLEN], seen = 0, left = POLLEN;
    bool known = false, use[POLLEN];
    for (int i = 0; i < POLLEN; i++) {
        level[i] = pollen_level(i, a->pollen[i]);
        known |= a->pollen[i] != NO_VALUE;
        seen += level[i] > 0;
        use[i] = true;
    }
    if (!seen) {
        L(11, 111, known ? T(OFF_SEASON) : T(NO_POLLEN), SmallB, WHITE);
        if (!known || season)
            L(11, 127, known ? T(OFF_SEASON_HINT) : T(NO_POLLEN_HINT), Caption, FAINT);
        return;
    }
    /* Room for four: the weakest go. Between equals olive and alder go first. */
    for (; left > 4; left--) {
        static const uint8_t order[POLLEN] = {4, 3, 5, 2, 1, 0};
        int worst = -1;
        for (int i = 0; i < POLLEN; i++)
            if (use[order[i]] && (worst < 0 || level[order[i]] < level[worst]))
                worst = order[i];
        use[worst] = false;
    }
    /* The bars are 42 wide. A longer name makes its column wider and the gaps smaller. */
    int column[POLLEN], sum = 0;
    const char *name[POLLEN];
    for (int i = 0; i < POLLEN; i++) {
        name[i] = text_in(os_language(), (text_t)(TEXT_BIRCH + i));
        int long_name = width(name[i], Caption);
        column[i] = long_name < 42 ? 42 : long_name > 60 ? 60 : long_name;
        sum += use[i] ? column[i] : 0;
    }
    int gap = (219 - sum) / 3 < 14 ? (219 - sum) / 3 : 14;
    for (int i = 0, x = 10; i < POLLEN; i++) {
        if (!use[i])
            continue;
        bool strong = level[i] > 2;
        label(s, x, 107, name[i], Caption, strong ? WHITE : FAINT, GFX_LEFT, column[i]);
        for (int q = 0; q < 4; q++)
            shade(s, x + q * 11, 125 - (q + 1) * 3, 9, (q + 1) * 3,
                  q < level[i] && strong ? 0xFFD23F : WHITE, q < level[i] ? 255 : 51);
        x += column[i] + gap;
    }
}

static void paint_air(const weather_t *w, gfx_surface_t *s)
{
    static const struct {
        text_t name;
        unsigned colour;
    } bands[] = {{TEXT_GOOD, 0x50F0E6},      {TEXT_FAIR, 0x50CCAA},
                 {TEXT_MODERATE, 0xF0E641},  {TEXT_POOR, 0xFF5050},
                 {TEXT_VERY_POOR, 0xC2185B}, {TEXT_EXTREMELY_POOR, 0x9C4DCC}};
    static const uint8_t full[PARTS] = {50, 100, 120, 130};
    const forecast_t *f = &w->saved.forecast;
    const air_t *a = &f->air;
    const char *language = os_language();
    bool known = w->look.age >= 0;
    sun_t sun = sun_of(f, w->look.today);
    scene_t c = {known && a->index != NO_VALUE && a->index > 40 ? FOG : SUN, noon_of(sun), sun, SEA,
                 HORIZON, 0, INK, .52f};
    gfx_surface_clip(s, &(gfx_rect_t){0, 0, GFX_W, 93});
    coast(s, &c);
    gfx_surface_clip(s, &(gfx_rect_t){0, 93, GFX_W, GFX_ROWS - 93});
    c.over = .866f; /* Darker behind the pollen. */
    coast(s, &c);
    gfx_surface_clip(s, NULL);

    char text[64], value[8];
    const char *corner = T(AIR_INDEX);
    if (downloading(w)) {
        corner = T(LOADING);
    } else if (known && w->air_trouble) {
        corner = text_in(language, trouble_words(w->air_trouble)->title);
    } else if (known && w->look.age) {
        clock_text(value, (int64_t)a->time + os_zone_offset(a->time) * 60);
        corner = (w->look.yesterday ? text_index_yesterday : text_index_from)(language, text,
                                                                              sizeof text, value);
    }
    int taken = label(s, 11, 17, T(AIR), SmallB, WHITE, GFX_LEFT, 100);
    label(s, 229, 17, corner, Caption, SOFT, GFX_RIGHT, 218 - taken - 8);

    bool number_known = known && a->index != NO_VALUE;
    snprintf(value, sizeof value, number_known ? "%u" : "--", a->index);
    number(s, 9, 63, value, 52, 122, GFX_LEFT, number_known ? 255 : 128);
    if (number_known) {
        int band = a->index > 100 ? 5 : a->index ? (a->index - 1) / 20 : 0;
        box(s, 11, 73, 5, 12, 2.5, bands[band].colour);
        fitted(s, 22, 84, text_in(language, bands[band].name), SmallB, WHITE, 116);
    }
    for (int i = 0; i < PARTS; i++) {
        static const char *const names[PARTS] = {NULL, "PM10", "NO2", "O3"};
        int y = 38 + i * 15, v = known ? a->part[i] : NO_VALUE;
        gfx_round_t bar = {GFX_FX(185), GFX_FX(y - 7), GFX_FX(44), GFX_FX(5), GFX_FX(2.5)};
        label(s, 142, y, i ? names[i] : T(FINE_DUST), Caption, SOFT, GFX_LEFT, 42);
        gfx_round(s, &bar, (gfx_ink_t){0xFFFF, 56});
        if (v == NO_VALUE)
            continue;
        int length = v >= full[i] ? 44 : (44 * v + full[i] / 2) / full[i];
        bar.w = GFX_FX(length < 5 ? 5 : length);
        gfx_round(s, &bar, (gfx_ink_t){0xFFFF, 255});
    }

    if (known) {
        paint_pollen(s, a, w->look.season);
    } else if (!downloading(w)) {
        const words_t *t = trouble_words(w->air_trouble ? w->air_trouble : NONE);
        fitted(s, 11, 111, w->air_trouble ? text_in(language, t->title) : T(NO_AIR), SmallB, WHITE,
               218);
        L(11, 127, text_in(language, w->air_trouble && t->hint != TEXT_LANGUAGE ? t->hint
                                                                                : t->action),
          Caption, FAINT);
    }
}

/* --- Places --- */

static void paint_place(const weather_t *w, gfx_surface_t *s, int row, int64_t utc)
{
    int i = places_top(w) + row, y = row * 45, temperature;
    int rows = row == 2 ? GFX_ROWS - y : 45;
    gfx_surface_clip(s, &(gfx_rect_t){0, (int16_t)y, GFX_W, (int16_t)rows});
    if (i >= w->list.count) {
        gfx_clear(s, rgb(INK));
        gfx_surface_clip(s, NULL);
        return;
    }
    bool on = i == w->cursor;
    scene_t c = {.horizon = HORIZON, .down = y - 46, .over = on ? .34f : .64f};
    bool known = row_now(w, i, utc, &temperature, &c);
    coast(s, &c);
    char value[12] = "--";
    if (known)
        degrees(value, temperature);
    number(s, on ? 160 : 158, y + 35, value, 36, 84, GFX_RIGHT, on ? 255 : 204);
    int right = (on ? 160 : 158) - (int)(gfx_number_width(value, GFX_FX(36), false) >> 8);
    const char *name = w->list.entry[i].place.name;
    gfx_style_t style = {os_font(on ? Medium : Row), GFX_LEFT, 0, {0xFFFF, 255}};
    gfx_text_ellipsis(s, 12, y + 21, name, strlen(name), right - 12 - 4, &style);
    bool coming = w->job == GET_OTHERS && !has_forecast(w, &w->list.entry[i].place);
    const char *word = known    ? kind_name(c.kind)
                       : coming ? T(LOADING)
                       : on     ? T(GET)
                                : T(NO_FORECAST);
    style.font = os_font(Caption);
    style.ink.alpha = on ? 255 : 204;
    gfx_text_ellipsis(s, 12, y + 36, word, strlen(word), right - 12 - 4, &style);
    gfx_surface_clip(s, NULL);
}

static void paint_places(weather_t *w, gfx_surface_t *s, int64_t utc, bool whole)
{
    int top = places_top(w);
    whole |= top != w->rows_top;
    for (int row = 0; row < 3; row++)
        if (whole || top + row == w->cursor || top + row == w->rows_cursor)
            paint_place(w, s, row, utc);
    w->rows_top = top;
    w->rows_cursor = w->cursor;
}

/* --- Search --- */

static int fitting_cities(const char *typed, uint8_t out[CITIES])
{
    int n = 0, first = in_russian() ? LATIN : 0, count = in_russian() ? CITIES : LATIN;
    for (int i = 0; i < count; i++) {
        int city = (first + i) % CITIES;
        if (name_fits(cities[city].place.name, typed))
            out[n++] = (uint8_t)city;
    }
    return n;
}

static int search_rows(const weather_t *w)
{
    uint8_t fits[CITIES];
    return w->answered ? w->found_count : fitting_cities(w->query, fits) + (w->query[0] != 0);
}

static void paint_search(const weather_t *w, gfx_surface_t *s)
{
    const char *language = os_language(), *typed = w->query;
    uint8_t fits[CITIES];
    int cities_fit = fitting_cities(w->query, fits), rows = search_rows(w);
    int room = w->answered ? 216 - width(T(NAMES), Caption) - 12 : 212;
    clear(s, INK);
    if (*typed) {
        while (width(typed, Title) > room)
            typed = next_char(typed);
        fill(s, 13 + L(12, 26, typed, Title, WHITE), 11, 2, 18, 0x5AC8FA);
    } else {
        fill(s, 12, 11, 2, 18, 0x5AC8FA);
        label(s, 18, 26, T(TYPE_NAME), Row, 0x9FB2C6, GFX_LEFT, 210);
    }
    if (w->answered)
        R(228, 25, T(NAMES), Caption, 0x9FB2C6);
    if (w->answered && !rows) {
        bool wait = w->job == GET_PLACES;
        const words_t *t = trouble_words(w->search_trouble ? w->search_trouble : NONE);
        fitted(s, 12, 60,
               wait                ? T(SEARCHING)
               : w->search_trouble ? text_in(language, t->title)
                                   : T(NOT_FOUND),
               SmallB, WHITE, 216);
        if (!wait && w->search_trouble) {
            L(12, 78, text_in(language, t->hint), Caption, FAINT);
            L(12, 130, T(AGAIN), Caption, 0x9FB2C6);
        }
        return;
    }
    int top = first_row(w->pick, rows, 4);
    for (int i = top; i < rows && i < top + 4; i++) {
        int y = 38 + (i - top) * 24;
        bool on = i == w->pick;
        char line[128], region[REGION] = "";
        const char *name = line;
        if (on)
            box(s, 4, y, 232, 24, 9, WHITE);
        if (w->answered) {
            name = w->found[i].place.name;
            strcpy(region, w->found[i].region);
        } else if (i < cities_fit) {
            const city_t *c = &cities[fits[i]];
            name = c->place.name;
            bool country = c->country != TEXT_LANGUAGE;
            snprintf(region, sizeof region, "%s%s%s", c->region ? c->region : "",
                     c->region && country ? ", " : "",
                     country ? text_in(language, c->country) : "");
        } else {
            text_search_for(language, line, sizeof line, w->query);
        }
        int wide = label(s, 12, y + 17, name, on ? RowB : Row, on ? 0 : WHITE, GFX_LEFT,
                         region[0] ? 150 : 216);
        if (region[0])
            label(s, 228, y + 16, region, Caption, on ? 0x4A5768 : 0x9FB2C6, GFX_RIGHT,
                  216 - wide - 10);
    }
    if (rows < 4 && !w->answered)
        L(12, 130, T(DATA), Caption, 0x9FB2C6);
}

/* --- The app --- */

static void open(void *app, int64_t now)
{
    weather_t *w = app;
    (void)now;
    list_typing(); /* In the search too, where the arrows then need Fn. */
    if (!load_places(w)) {
        memset(&w->list, 0, sizeof w->list);
        w->list.version = VERSION;
        w->list.count = sizeof first_places;
        const uint8_t *first = in_russian() ? first_russian : first_places;
        for (int i = 0; i < w->list.count; i++)
            w->list.entry[i].place = cities[first[i]].place;
        os_forecast_t home;
        os_weather_read(&home);
        place_t p = {.latitude = home.place.latitude, .longitude = home.place.longitude,
                     .land = CITY};
        memcpy(p.name, home.place.name, NAME);
        if (home.first && valid_place(&p)) {
            for (int i = 0; i < CITIES; i++)
                if (same_place(&cities[i].place, &p))
                    p.land = cities[i].place.land;
            put_first(w, &p);
        }
    }
    if (!load_forecast(w))
        memset(&w->saved, 0, sizeof w->saved);
    w->saved.version = VERSION;
    int at = w->saved.forecast.first ? find_place(w, &w->saved.forecast.place) : -1;
    w->shown = w->cursor = at < 0 ? 0 : at;
    w->dirty = true;
}

static void close(void *app)
{
    weather_t *w = app;
    if (w->home_due) { /* The forecast has arrived, the air is still on its way. */
        drop_job(w);
        poll(w, 0);
    }
}

static void show_view(weather_t *w, view_t view)
{
    w->view = view;
    w->cursor = w->shown;
    glide_set(&w->hour, w->hour.to);
    glide_set(&w->day, w->day.to);
    w->dirty = true;
}

static void show_place(weather_t *w, int i)
{
    if (i != w->shown) {
        w->trouble = w->air_trouble = FINE;
        if (downloading(w))
            drop_job(w);
    }
    w->shown = i;
    glide_set(&w->hour, 0);
    glide_set(&w->day, 0);
    show_view(w, VIEW_HOURS);
}

static void remove_place(weather_t *w)
{
    list_t *l = &w->list;
    if (l->count < 2)
        return;
    if (downloading(w) && same_place(&w->asked, &l->entry[w->cursor].place))
        drop_job(w);
    l->count--;
    memmove(&l->entry[w->cursor], &l->entry[w->cursor + 1],
            (size_t)(l->count - w->cursor) * sizeof *l->entry);
    if (w->shown == w->cursor)
        w->trouble = w->air_trouble = FINE;
    if (w->shown > w->cursor || w->shown == l->count)
        w->shown--;
    if (w->cursor == l->count)
        w->cursor--;
    save(w, false);
    w->dirty = true;
}

static void typed_changed(weather_t *w)
{
    if (w->job == GET_PLACES)
        drop_job(w);
    w->answered = false;
    w->pick = 0;
    w->dirty = true;
}

/* The bytes of the query with its end: about as many letters in each alphabet. */
static size_t query_room(const weather_t *w)
{
    return in_russian() ? sizeof w->query : 40;
}

/* Adds what the key types. Only letters begin a search. */
static bool type(weather_t *w, const os_key_t *k)
{
    char typed[4] = "";
    size_t length = w->view == VIEW_SEARCH ? strlen(w->query) : 0;
    os_key_t big = *k;
    if (!length && k->code >= 0x430 && k->code <= 0x44f)
        big.code -= 0x20;
    if (!length && k->code == 0x451) /* ё */
        big.code = 0x401;
    size_t n = os_key_text(&big, typed);
    char low = (char)(typed[0] | 32);
    bool letter = n > 1 || (n && low >= 'a' && low <= 'z');
    if (!letter && (!length || (typed[0] != ' ' && typed[0] != '-' && typed[0] != '\'')))
        return false;
    if (w->view != VIEW_SEARCH) {
        show_view(w, VIEW_SEARCH);
        w->query[0] = 0;
    }
    if (length + n < query_room(w)) {
        if (!length && n == 1)
            typed[0] = (char)(typed[0] & ~32);
        memcpy(w->query + length, typed, n);
        w->query[length + n] = 0;
        typed_changed(w);
    }
    return true;
}

static bool search_key(weather_t *w, const os_key_t *k)
{
    bool press = k->kind == OS_PRESS;
    int rows = search_rows(w), step = arrow(k->code);
    if (k->code == OS_KEY_ESC || (k->code == OS_KEY_BACKSPACE && !w->query[0])) {
        if (press) {
            typed_changed(w);
            show_view(w, VIEW_PLACES);
        }
        return true;
    }
    if (k->code == OS_KEY_BACKSPACE) {
        edit(w->query, sizeof w->query, k, false);
        typed_changed(w);
        return true;
    }
    if (k->code == OS_KEY_UP || k->code == OS_KEY_DOWN) {
        int pick = w->pick + step;
        if (pick >= 0 && pick < rows) {
            w->pick = pick;
            w->dirty = true;
        }
        return true;
    }
    if (k->code != OS_KEY_ENTER)
        return type(w, k);
    if (!press || w->job == GET_PLACES)
        return true;
    uint8_t fits[CITIES];
    int n = fitting_cities(w->query, fits);
    if (w->answered ? !rows : w->pick >= n) {
        if (w->query[0])
            ask_places(w);
        return true;
    }
    place_t p = w->answered ? w->found[w->pick].place : cities[fits[w->pick]].place;
    for (int i = 0; i < CITIES; i++)
        if (same_place(&cities[i].place, &p))
            p.land = cities[i].place.land;
    place_t was = *shown_place(w);
    put_first(w, &p);
    if (!same_place(&was, &p)) {
        w->trouble = w->air_trouble = FINE;
        if (downloading(w))
            drop_job(w);
    }
    w->answered = false;
    save(w, false);
    show_place(w, 0);
    ask_forecast(w);
    return true;
}

/* Moves the hour or the day. */
static void move(weather_t *w, glide_t *g, int to, int last, int64_t now)
{
    if (to < 0 || to > last || to == g->to)
        return;
    glide_to(g, to, now);
    w->dirty |= g == &w->hour; /* The scene of the new hour, once. */
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    weather_t *w = app;
    list_learn(&w->cyrillic, k);
    os_key_t meant = w->view == VIEW_SEARCH ? *k : list_arrow_of(k, w->cyrillic);
    k = &meant;
    if (k->kind == OS_RELEASE)
        return false;
    bool press = k->kind == OS_PRESS;
    if (w->trouble) {
        w->trouble = FINE;
        w->dirty = true;
    }
    if (w->view == VIEW_SEARCH)
        return search_key(w, k);
    int step = arrow(k->code);
    bool ready = w->look.trouble == FINE;
    switch (k->code) {
    case OS_KEY_UP:
    case OS_KEY_DOWN:
        if (press && (int)w->view + step >= 0 && (int)w->view + step <= VIEW_PLACES)
            show_view(w, (view_t)((int)w->view + step));
        return true;
    case OS_KEY_LEFT:
    case OS_KEY_RIGHT:
        if (w->view == VIEW_HOURS && ready)
            move(w, &w->hour, w->hour.to + step, SHOWN_HOURS - 1, now);
        else if (w->view == VIEW_WEEK && ready)
            move(w, &w->day, w->day.to + step, week_days(w) - 1, now);
        else if (w->view == VIEW_PLACES && w->cursor + step >= 0 &&
                 w->cursor + step < w->list.count)
            w->cursor += step;
        return true;
    case OS_KEY_ESC:
        if (w->view != VIEW_HOURS || !w->hour.to || !ready)
            return false;
        move(w, &w->hour, 0, SHOWN_HOURS - 1, now);
        return true;
    case OS_KEY_BACKSPACE:
        if (press && w->view == VIEW_PLACES)
            remove_place(w);
        return w->view == VIEW_PLACES;
    case OS_KEY_ENTER:
        if (!press)
            return true;
        if (w->view == VIEW_PLACES) {
            show_place(w, w->cursor);
            int64_t utc = utc_now(), stamp = w->saved.forecast.stamp;
            if (!standing(w, utc) && stamp && utc >= stamp && utc <= stamp + HOUR)
                return true;
        }
        ask_forecast(w);
        return true;
    default:
        return type(w, k);
    }
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    weather_t *w = app;
    int64_t utc = utc_now();
    poll(w, utc);
    look_t look = look_now(w, utc);
    if (memcmp(&look, &w->look, sizeof look)) {
        /* Another day may leave fewer of them. */
        if (w->view == VIEW_WEEK && w->day.to > DAYS - 1 - look.today)
            glide_set(&w->day, DAYS - 1 - look.today);
        w->look = look;
        w->dirty = true;
    }

    float hour = glide_at(&w->hour, now, .04f), day = glide_at(&w->day, now, .01f);
    bool gliding = false;
    if (w->view == VIEW_SEARCH) {
        if (w->dirty)
            paint_search(w, s);
    } else if (w->view == VIEW_PLACES) {
        if (w->dirty || w->rows_cursor != w->cursor)
            paint_places(w, s, utc, w->dirty);
    } else if (look.trouble) {
        if (w->dirty)
            paint_trouble(w, s, (trouble_t)look.trouble);
    } else if (w->view == VIEW_AIR) {
        if (w->dirty)
            paint_air(w, s);
    } else if (w->view == VIEW_HOURS) {
        if (w->dirty)
            paint_hours(w, s, now);
        else
            move_marker(w, s, hour);
        gliding = hour != (float)w->hour.to;
    } else {
        if (w->dirty) {
            paint_week(w, s, day, 0, GFX_W);
            w->day_at = day;
        } else if (day != w->day_at) {
            move_day(w, s, day);
        }
        gliding = day != (float)w->day.to;
    }
    if (w->dirty)
        w->wake = -1;
    w->dirty = false;

    if (gliding)
        return now;
    if (w->job)
        return now + POLL;
    if (w->wake < 0 || (w->wake && w->wake <= utc))
        w->wake = next_change(w, utc);
    return w->wake ? now + (w->wake - utc) * 1000000 : OS_NEVER;
}

const os_app_t app_weather = {SUMIOS_API, sizeof(weather_t), open, close, key, draw};
