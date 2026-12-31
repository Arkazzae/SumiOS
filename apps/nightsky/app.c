/* Leave space for the star catalogue within the USB transfer limit. */
#ifdef __XTENSA__
#pragma GCC optimize("Os")
#endif

#include "app.h"
#include "places.h"

static const struct {
    unsigned key;
    text_t title;
} menu[] = {{'c', TEXT_CAL},  {'f', TEXT_FIND},  {'p', TEXT_PLACE},
            {'t', TEXT_TIME}, {'n', TEXT_NIGHT}, {'l', TEXT_LINES},
            {'z', TEXT_ZOOM}, {' ', TEXT_FULL},  {'m', TEXT_MANUAL}};

static void change(night_t *a, int mode)
{
    a->mode = mode;
    a->cursor = 0;
    a->query[0] = 0;
    a->invalid = false;
    os_typing(mode == FIND || mode == PLACE || mode == COORDS);
}

static void save(night_t *a)
{
    a->unsaved = !os_save("settings", &a->prefs, sizeof(a->prefs));
}

static void read_weather(night_t *a)
{
    os_forecast_t forecast = {0};
    os_weather_read(&forecast);
    a->weather = forecast.first ? forecast.place : (os_place_t){0};
}

static void use_place(night_t *a, int city)
{
    a->prefs.city = (int16_t)city;
    if (city == WEATHER)
        a->place = a->weather;
    else if (city == CUSTOM)
        a->place = (os_place_t){"", a->prefs.lat, a->prefs.lon};
    else {
        a->place = (os_place_t){"", cities[city].lat, cities[city].lon};
        copy_text(a->place.name, sizeof a->place.name, os_city_name(city));
    }
    if (!a->place.name[0])
        copy_text(a->place.name, sizeof a->place.name, T(COORDS));
    a->tracker = (tracker_t){0};
    a->view = look(a->place.latitude < 0 ? 0 : 180, 32);
    a->computed = INT64_MIN;
    a->chosen = -1;
    a->offset = 0;
    change(a, MAP);
}

static void matches(night_t *a)
{
    const char *q = a->query;
    a->count = a->cursor = 0;
    if (a->mode == PLACE) {
        if (*a->weather.name && (!*q || contains(a->weather.name, q)))
            a->results[a->count++] = WEATHER;
        int city = os_city_find(q, 0);
        if (a->count == 0 && city >= 0 && city < ITEMS(cities)) {
            a->results[a->count++] = city;
            city = os_city_find(q, city + 1);
        }
        if (!*q || contains(T(COORDS), q))
            a->results[a->count++] = CUSTOM;
        while (city >= 0 && city < ITEMS(cities)) {
            a->results[a->count++] = city;
            city = os_city_find(q, city + 1);
        }
    } else {
        /* Keep the same order while typing, with visible objects first. */
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < OBJECTS; i++)
                if ((object(a, i).z < 0) == pass &&
                    (!*q || contains(object_name(i, os_language()), q) ||
                     contains(object_name(i, "en"), q)))
                    a->results[a->count++] = i;
    }
}

static void start(void *app, int64_t now)
{
    (void)now;
    night_t *a = app;
    for (int i = 0; i < ITEMS(stars); ++i)
        unpack(a->xyz[i], stars[i]);
    read_weather(a);
    settings_t p;
    bool valid = os_load("settings", &p, sizeof p) == sizeof p && p.city >= CUSTOM &&
                 p.city < ITEMS(cities) && p.lat >= -90000 && p.lat <= 90000 && p.lon >= -180000 &&
                 p.lon <= 180000 && p.zoom < 3;
    a->prefs = valid ? p : (settings_t){.city = WEATHER};
    if (a->prefs.city != WEATHER || a->weather.name[0])
        use_place(a, a->prefs.city);
    else {
        a->chosen = -1;
        change(a, PLACE);
        matches(a);
    }
}

static void finish(void *app)
{
    (void)app;
}

static void update(night_t *a)
{
    os_time_t t;
    a->clock = os_time(&t);
    if (!a->clock || !*a->place.name)
        return;
    int64_t utc = sky_utc(&t) + a->offset * 60;
    if (a->computed == INT64_MIN || utc < a->computed || utc - a->computed >= 5) {
        sky_compute(&a->sky, utc, &a->place);
        a->computed = utc;
        if (a->centered && a->chosen >= 0 && !a->tracker.tracking) {
            ray_t v = object(a, a->chosen);
            a->view = look(azimuth(v), bound(altitude(v), 0, 90));
        }
    }
    int shifted = t.hour * 60 + t.minute + a->offset;
    if (a->offset)
        shifted += os_zone_offset(utc) - t.zone;
    a->day = (shifted + 8 * 1440) / 1440 - 8;
    a->minutes = shifted - a->day * 1440;
}

/* Decimal degrees, separated by a space. West and south are negative. */
static bool coordinate(const char **at, int limit, int32_t *out)
{
    const char *p = *at;
    while (*p == ' ')
        p++;
    bool negative = *p == '-';
    if (negative || *p == '+')
        p++;
    if (*p < '0' || *p > '9')
        return false;
    int value = 0;
    while (*p >= '0' && *p <= '9') {
        value = value * 10 + (*p++ - '0');
        if (value > limit)
            return false;
    }
    value *= 1000;
    if (*p == '.' || *p == ',') {
        p++;
        if (*p < '0' || *p > '9')
            return false;
        int k = 100;
        while (*p >= '0' && *p <= '9') {
            value += (*p++ - '0') * k;
            k /= 10;
        }
    }
    *out = negative ? -value : value;
    *at = p;
    return value <= limit * 1000;
}

static bool list_key(night_t *a, const os_key_t *k)
{
    int code = k->code;
    if (code == OS_KEY_ESC) {
        if (a->mode == COORDS) {
            change(a, PLACE);
            matches(a);
        } else if (!*a->place.name)
            return false;
        else
            change(a, MAP);
    } else if (a->mode != COORDS && arrow(code))
        a->cursor = step(a->cursor, arrow(code), a->count);
    else if (code == OS_KEY_ENTER && k->kind == OS_PRESS) {
        if (a->mode == COORDS) {
            const char *p = a->query;
            int32_t lat, lon;
            if (!coordinate(&p, 90, &lat) || *p != ' ' || !coordinate(&p, 180, &lon) || *p) {
                a->invalid = true;
                return true;
            }
            a->prefs.lat = lat;
            a->prefs.lon = lon;
            use_place(a, CUSTOM);
            save(a);
        } else if (a->count) {
            int id = a->results[a->cursor];
            if (a->mode == FIND) {
                a->chosen = id;
                a->plain = false;
                a->centered = !a->tracker.tracking;
                a->computed = INT64_MIN;
                change(a, MAP);
            } else if (id == CUSTOM)
                change(a, COORDS);
            else {
                use_place(a, id);
                save(a);
            }
        }
    } else if (edit(a->query, sizeof a->query, k, false)) {
        a->invalid = false;
        if (a->mode != COORDS)
            matches(a);
    }
    return true;
}

static bool reference(const night_t *a, int i)
{
    if (i < 0 || i >= FIRST_FIGURE || (i >= URANUS && i < BODIES))
        return false;
    ray_t v = object(a, i);
    return v.z > .05f && v.z < .99f && dot(v, a->sky.sun) < .96f;
}

static void next_anchor(night_t *a, int amount)
{
    for (int i = 0; i < FIRST_FIGURE; i++) {
        a->anchor = step(a->anchor, amount, FIRST_FIGURE);
        if (reference(a, a->anchor))
            return;
    }
    a->anchor = -1;
}

static void calibrate(night_t *a, int64_t now, bool quick)
{
    a->offset = 0;
    a->computed = INT64_MIN;
    a->centered = false;
    a->plain = false;
    update(a);
    a->since = now;
    a->answered = false;
    if (quick) {
        a->tracker.tracking = false;
        change(a, AIM);
    } else {
        a->tracker = (tracker_t){0};
        change(a, ZERO);
    }
    if (!quick || !reference(a, a->anchor))
        a->anchor = reference(a, a->chosen) ? a->chosen : -1;
    if (a->anchor < 0)
        next_anchor(a, 1);
}

static void sample(night_t *a, int64_t now)
{
    tracker_t *t = &a->tracker;
    bool following = t->tracking;
    if (!following && a->mode != ZERO && a->mode != AIM)
        return;
    os_tilt_t acc;
    int16_t rate[3];
    a->answered = os_tilt(&acc) && os_turn(rate);
    if (a->answered) {
        sky_sample(t, acc, rate, now);
        if (a->mode == ZERO && t->ready)
            change(a, AIM);
        if (a->mode == AIM && !reference(a, a->anchor))
            next_anchor(a, 1);
        if (t->tracking)
            a->view = t->view;
    } else if (now - (t->last ? t->last : a->since) > (following ? GAP_US : 1500000))
        t->tracking = false;
    else
        return;
    if ((following && !t->tracking) || !a->answered) {
        a->tracker = (tracker_t){0};
        change(a, LOST);
    }
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    night_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    unsigned c = lower(k->code);
    int d = arrow(c);
    if (a->mode == FIND || a->mode == PLACE || a->mode == COORDS)
        return list_key(a, k);
    if (k->kind == OS_REPEAT && !d && c != '-' && c != '=')
        return true;
    if (!a->clock)
        return c != OS_KEY_ESC;
    if (a->mode == ZERO || a->mode == AIM || a->mode == LOST) {
        if (c == OS_KEY_ESC)
            change(a, MAP);
        else if (c == 'c')
            calibrate(a, now, false);
        else if (a->mode == AIM) {
            if (d)
                next_anchor(a, d);
            if (c == OS_KEY_ENTER && a->answered && a->anchor >= 0 && reference(a, a->anchor) &&
                sky_align(&a->tracker, object(a, a->anchor))) {
                a->view = a->tracker.view;
                change(a, MAP);
            }
        }
        return true;
    }
    if (a->mode == MENU) {
        if (d) {
            a->cursor = step(a->cursor, d, ITEMS(menu));
            return true;
        }
        if (c == OS_KEY_ENTER)
            c = menu[a->cursor].key;
        change(a, MAP);
        if (c == OS_KEY_ESC || c == OS_KEY_TAB)
            return true;
    }
    if (a->mode == TIME) {
        if (d) {
            int delta = c == OS_KEY_UP ? 60 : c == OS_KEY_DOWN ? -60 : d * 15;
            a->offset = (int)bound(a->offset + delta, -7 * 1440, 7 * 1440);
        } else if (c == '0')
            a->offset = 0;
        else if (c == OS_KEY_ESC || c == OS_KEY_ENTER || c == 't') {
            if (c == OS_KEY_ESC)
                a->offset = a->old_offset;
            change(a, MAP);
        }
        return true;
    }
    if (c == OS_KEY_ESC) {
        if (a->plain)
            a->plain = false;
        else if (a->chosen >= 0) {
            a->chosen = -1;
            a->centered = false;
        } else if (a->offset)
            a->offset = 0;
        else if (a->tracker.tracking)
            a->tracker.tracking = false;
        else
            return false;
    } else if (c == OS_KEY_TAB || c == OS_KEY_ENTER)
        change(a, MENU);
    else if (c == 'f' || c == 'p') {
        if (c == 'p')
            read_weather(a);
        change(a, c == 'p' ? PLACE : FIND);
        matches(a);
    } else if (c == 'c')
        calibrate(a, now, a->tracker.tracking);
    else if (c == 't') {
        a->old_offset = a->offset;
        change(a, TIME);
    } else if (c == '0')
        a->offset = 0;
    else if (c == ' ')
        a->plain = !a->plain;
    else if (c == 'n' || c == 'l' || c == 'z' || c == '=' || c == '+' || c == '-') {
        if (c == 'n')
            a->prefs.red = !a->prefs.red;
        else if (c == 'l')
            a->prefs.hidden = !a->prefs.hidden;
        else
            a->prefs.zoom = step(a->prefs.zoom, c == '-' ? -1 : 1, 3);
        save(a);
    } else if (c == 'm' || d) {
        a->tracker.tracking = false;
        a->centered = false;
        ray_t dir = a->view.y;
        float speed = (k->kind == OS_REPEAT ? 8.f : 4.f) / (1 + a->prefs.zoom);
        bool side = c == OS_KEY_RIGHT || c == OS_KEY_LEFT;
        a->view = look(azimuth(dir) + (side ? d * speed : 0),
                       bound(altitude(dir) - (side ? 0 : d * speed), 0, 89.9f));
    } else
        return false;
    return true;
}

#include "render.h"

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    night_t *a = app;
    update(a);
    if (a->clock)
        sample(a, now);
    show(a, s, now);
    return a->tracker.tracking || a->mode == ZERO || a->mode == AIM ? now : now + 1000000;
}

const os_app_t app_nightsky = {SUMIOS_API, sizeof(night_t), start, finish, key, draw};
