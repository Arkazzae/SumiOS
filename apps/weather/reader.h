/* Reads the answers of Open-Meteo: JSON text in memory, no allocation, no floating point.
 *
 * An answer is checked as a whole before anything is taken from it, and it is taken whole or not at
 * all. Numbers become thousandths, which is exact for all that the service sends. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "sumios.h"

enum { HOURS = 48, DAYS = 7, PARTS = 4, POLLEN = 6, FOUND = 4, STEPS = 12 };
enum { NAME = 32, REGION = 64 };
enum { NO_BYTE = 255, NO_FEEL = -128, NO_VALUE = 0xffff }; /* What the service does not know. */

/* The three shapes of land in the scene. */
typedef enum { SEA, HILLS, CITY } land_t;

typedef struct {
    char name[NAME];
    int32_t latitude, longitude; /* In 1/1000 of a degree. */
    uint32_t land;
} place_t;

typedef struct {
    int8_t temperature, feels;
    uint8_t rain, code, wind; /* Chance in percent, WMO code, km/h. */
} hour_t;

typedef struct {
    uint32_t start, rise, set; /* UTC. 0 for a sun that does not rise or set. */
    int8_t high, low;
    uint8_t code, rain, wind, spare[3];
} day_t;

typedef struct {
    uint32_t time; /* UTC, 0 for none. */
    uint16_t index, part[PARTS], pollen[POLLEN], spare;
} air_t;

typedef struct {
    place_t place;
    uint32_t first, stamp; /* The first hour and the download, UTC. The stamp is 0 when unknown. */
    int32_t offset;        /* Seconds the place is ahead of UTC. */
    hour_t hours[HOURS];
    day_t days[DAYS];
    air_t air;
} forecast_t;

/* A day of a place that is only a row in the list, in steps of two hours. */
typedef struct {
    uint32_t first; /* UTC. */
    int32_t offset; /* Seconds. */
    day_t day;      /* The start and the sun. */
    int8_t temperature[STEPS];
    uint8_t code[STEPS];
} row_t;

typedef struct {
    place_t place;
    char region[REGION];
} found_t;

/* --- JSON --- */

static const char *json_space(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t'))
        p++;
    return p;
}

static int json_hex(const char *p, const char *end)
{
    int v = 0;
    if (end - p < 4)
        return -1;
    for (int i = 0; i < 4; i++) {
        int c = p[i], low = c | 32;
        if (c >= '0' && c <= '9')
            v = v * 16 + c - '0';
        else if (low >= 'a' && low <= 'f')
            v = v * 16 + low - 'a' + 10;
        else
            return -1;
    }
    return v;
}

static const char *json_digits(const char *p, const char *end)
{
    while (p < end && *p >= '0' && *p <= '9')
        p++;
    return p;
}

/* Each of these returns the end of what starts at p, or NULL when it is not valid. */
static const char *json_text(const char *p, const char *end)
{
    if (p == end || *p != '"')
        return NULL;
    for (p++; p < end; p++) {
        if ((unsigned char)*p < 32)
            return NULL;
        if (*p == '"')
            return p + 1;
        if (*p != '\\')
            continue;
        if (++p == end || !memchr("\"\\/bfnrtu", *p, 9))
            return NULL;
        if (*p == 'u') {
            if (json_hex(p + 1, end) < 0)
                return NULL;
            p += 4;
        }
    }
    return NULL;
}

static const char *json_number(const char *p, const char *end)
{
    p += p < end && *p == '-';
    const char *q = json_digits(p, end);
    if (q == p || (*p == '0' && q > p + 1))
        return NULL;
    if (q < end && *q == '.') {
        p = q + 1;
        q = json_digits(p, end);
        if (q == p)
            return NULL;
    }
    if (q < end && (*q == 'e' || *q == 'E')) {
        p = q + 1;
        p += p < end && (*p == '-' || *p == '+');
        q = json_digits(p, end);
        if (q == p)
            return NULL;
    }
    return q;
}

static const char *json_value(const char *p, const char *end, int depth)
{
    p = json_space(p, end);
    if (p == end)
        return NULL;
    if (*p == '"')
        return json_text(p, end);
    if (*p != '{' && *p != '[') {
        static const char *const words[] = {"null", "true", "false"};
        for (int i = 0; i < 3; i++) {
            size_t n = strlen(words[i]);
            if ((size_t)(end - p) >= n && !memcmp(p, words[i], n))
                return p + n;
        }
        return json_number(p, end);
    }
    if (!depth)
        return NULL;
    char last = *p == '{' ? '}' : ']';
    p = json_space(p + 1, end);
    if (p < end && *p == last)
        return p + 1;
    for (;;) {
        if (last == '}') {
            p = json_text(json_space(p, end), end);
            p = p ? json_space(p, end) : end;
            if (p == end || *p++ != ':')
                return NULL;
        }
        p = json_value(p, end, depth - 1);
        p = p ? json_space(p, end) : end;
        if (p == end)
            return NULL;
        if (*p == last)
            return p + 1;
        if (*p++ != ',')
            return NULL;
    }
}

/* Whether the whole text is one valid value that opens with `bracket`. All functions below need a
 * text that passed. */
static bool json_opens(const char *p, const char *end, char bracket)
{
    p = json_space(p, end);
    if (p == end || *p != bracket)
        return false;
    p = json_value(p, end, 6);
    return p && json_space(p, end) == end;
}

static bool json_whole(const char *p, const char *end)
{
    return json_opens(p, end, '{');
}

/* The value of a key in the object at p, or NULL. */
static const char *json_find(const char *p, const char *end, const char *key)
{
    size_t n = strlen(key);
    if (!p || *p != '{')
        return NULL;
    p = json_space(p + 1, end);
    while (*p == '"') {
        const char *name = p + 1;
        p = json_text(p, end);
        bool same = (size_t)(p - 1 - name) == n && !memcmp(name, key, n);
        p = json_space(json_space(p, end) + 1, end); /* Past the colon. */
        if (same)
            return p;
        p = json_space(json_value(p, end, 6), end);
        if (*p != ',')
            return NULL;
        p = json_space(p + 1, end);
    }
    return NULL;
}

/* A number in thousandths, rounded. False for anything else and for more than 9 * 10^14. */
static bool json_milli(const char *p, const char *end, int64_t *out)
{
    if (!p || !(*p == '-' || (*p >= '0' && *p <= '9')))
        return false;
    bool minus = *p == '-', fraction = false;
    int64_t v = 0;
    int shift = 3, digits = 0;
    for (p += minus; p < end; p++) {
        if (*p == '.') {
            fraction = true;
            continue;
        }
        if (*p < '0' || *p > '9')
            break;
        if (digits < 17) {
            v = v * 10 + *p - '0';
            digits += v > 0;
            shift -= fraction;
        } else {
            shift += !fraction;
        }
    }
    if (p < end && (*p == 'e' || *p == 'E')) {
        bool down = *++p == '-';
        int e = 0;
        for (p += *p == '-' || *p == '+'; p < end && *p >= '0' && *p <= '9'; p++)
            e = e < 10000 ? e * 10 + *p - '0' : e;
        shift += down ? -e : e;
    }
    for (; shift > 0 && v; shift--) {
        if (v > INT64_C(90000000000000000))
            return false;
        v *= 10;
    }
    for (; shift < 0 && v; shift++)
        v = shift == -1 ? (v + 5) / 10 : v / 10;
    if (v > INT64_C(900000000000000000))
        return false;
    *out = minus ? -v : v;
    return true;
}

/* A whole number between two bounds, the nearest one. `unknown` takes the place of null. */
static bool json_int(const char *p, const char *end, int64_t low, int64_t high,
                     const int64_t *unknown, int64_t *out)
{
    int64_t v;
    if (p && *p == 'n' && unknown) {
        *out = *unknown;
        return true;
    }
    if (!json_milli(p, end, &v))
        return false;
    v = (v + (v < 0 ? -500 : 500)) / 1000;
    if (v < low || v > high)
        return false;
    *out = v;
    return true;
}

/* An array of exactly n numbers. */
static bool json_row(const char *object, const char *end, const char *key, int n, int64_t low,
                     int64_t high, const int64_t *unknown, int64_t *out)
{
    const char *p = json_find(object, end, key);
    if (!p || *p != '[')
        return false;
    for (int i = 0; i < n; i++) {
        p = json_space(p + 1, end); /* Past the bracket or the comma. */
        if (*p == ']' || !json_int(p, end, low, high, unknown, &out[i]))
            return false;
        p = json_space(json_value(p, end, 6), end);
        if (*p != (i == n - 1 ? ']' : ','))
            return false;
    }
    return true;
}

/* Adds one character unless it would not fit whole. */
static bool put_utf8(char *out, size_t size, size_t *n, uint32_t c)
{
    static const uint8_t lead[] = {0, 0xc0, 0xe0, 0xf0};
    int more = c < 0x80 ? 0 : c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    if (*n + (size_t)more + 1 >= size)
        return false;
    out[(*n)++] = (char)(lead[more] | c >> (6 * more));
    while (more--)
        out[(*n)++] = (char)(0x80 | (c >> (6 * more) & 63));
    return true;
}

/* Copies a string and cuts it between two characters when it is too long. What is not a character
 * becomes U+FFFD. */
static bool json_string(const char *p, const char *end, char *out, size_t size)
{
    size_t n = 0;
    out[0] = 0;
    if (!p || *p != '"')
        return false;
    const char *last = json_text(p, end) - 1;
    for (p++; p < last;) {
        uint32_t c;
        if (*p != '\\') {
            c = gfx_utf8(&p, last);
        } else if (p[1] != 'u') {
            c = strchr("\"\\/", p[1]) ? (uint8_t)p[1] : ' ';
            p += 2;
        } else {
            c = (uint32_t)json_hex(p + 2, last);
            p += 6;
            if (c >= 0xd800 && c < 0xdc00 && last - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                uint32_t low = (uint32_t)json_hex(p + 2, last);
                if (low >= 0xdc00 && low < 0xe000) {
                    c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00);
                    p += 6;
                }
            }
        }
        if (c < 32 || c == 127 || (c >= 0xd800 && c < 0xe000))
            c = 0xfffd;
        if (!put_utf8(out, size, &n, c))
            break;
    }
    out[n] = 0;
    return true;
}

/* --- The answers --- */

static const int64_t no_byte = NO_BYTE, no_feel = NO_FEEL, no_value = NO_VALUE, no_time = 0;

static uint8_t wind_byte(int64_t v)
{
    return (uint8_t)(v == NO_BYTE + 1000 ? NO_BYTE : v < NO_BYTE ? v : NO_BYTE - 1);
}

/* The times of n hours, each one hour after the last. */
static bool read_hours(const char *hourly, const char *end, int n, int64_t *v)
{
    if (!json_row(hourly, end, "time", n, 1, UINT32_MAX - 14 * 86400, NULL, v))
        return false;
    for (int i = 1; i < n; i++)
        if (v[i] != v[0] + i * 3600)
            return false;
    return true;
}

/* Near the poles these two may be missing, null or far from the day. */
static bool read_sun(const char *daily, const char *end, int n, day_t *days)
{
    for (int set = 0; set < 2; set++) {
        const char *key = set ? "sunset" : "sunrise";
        int64_t v[DAYS] = {0};
        if (json_find(daily, end, key) &&
            !json_row(daily, end, key, n, 0, UINT32_MAX, &no_time, v))
            return false;
        for (int i = 0; i < n; i++) {
            int64_t from_start = v[i] - days[i].start;
            uint32_t time = from_start >= -86400 && from_start <= 2 * 86400 ? (uint32_t)v[i] : 0;
            if (set)
                days[i].set = time;
            else
                days[i].rise = time;
        }
    }
    return true;
}

/* Fills everything but the place, the stamp and the air. */
static bool read_forecast(const char *p, size_t size, forecast_t *out)
{
    static const int64_t no_wind = NO_BYTE + 1000;
    const char *end = p + size;
    int64_t v[HOURS];
    if (!json_whole(p, end))
        return false;
    p = json_space(p, end);
    if (!json_int(json_find(p, end, "utc_offset_seconds"), end, -54000, 54000, NULL, v))
        return false;
    out->offset = (int32_t)v[0];

    const char *o = json_find(p, end, "hourly");
    if (!read_hours(o, end, HOURS, v))
        return false;
    out->first = (uint32_t)v[0];
    if (!json_row(o, end, "temperature_2m", HOURS, -100, 80, NULL, v))
        return false;
    for (int i = 0; i < HOURS; i++)
        out->hours[i].temperature = (int8_t)v[i];
    if (!json_row(o, end, "apparent_temperature", HOURS, -120, 100, &no_feel, v))
        return false;
    for (int i = 0; i < HOURS; i++)
        out->hours[i].feels = (int8_t)v[i];
    if (!json_row(o, end, "precipitation_probability", HOURS, 0, 100, &no_byte, v))
        return false;
    for (int i = 0; i < HOURS; i++)
        out->hours[i].rain = (uint8_t)v[i];
    if (!json_row(o, end, "weather_code", HOURS, 0, 99, NULL, v))
        return false;
    for (int i = 0; i < HOURS; i++)
        out->hours[i].code = (uint8_t)v[i];
    if (!json_row(o, end, "wind_speed_10m", HOURS, 0, 600, &no_wind, v))
        return false;
    for (int i = 0; i < HOURS; i++)
        out->hours[i].wind = wind_byte(v[i]);

    o = json_find(p, end, "daily");
    if (!json_row(o, end, "time", DAYS, 1, UINT32_MAX - 7 * 86400, NULL, v))
        return false;
    /* A day has 23 to 25 hours, and the first hour is in the first day. */
    for (int i = 0; i < DAYS; i++) {
        out->days[i].start = (uint32_t)v[i];
        if (i && (v[i] < v[i - 1] + 82800 || v[i] > v[i - 1] + 90000))
            return false;
    }
    if (out->first + INT64_C(3600) <= v[0] || out->first >= v[1])
        return false;
    if (!json_row(o, end, "weather_code", DAYS, 0, 99, NULL, v))
        return false;
    for (int i = 0; i < DAYS; i++)
        out->days[i].code = (uint8_t)v[i];
    if (!json_row(o, end, "temperature_2m_max", DAYS, -100, 80, NULL, v))
        return false;
    for (int i = 0; i < DAYS; i++)
        out->days[i].high = (int8_t)v[i];
    if (!json_row(o, end, "temperature_2m_min", DAYS, -100, 80, NULL, v))
        return false;
    for (int i = 0; i < DAYS; i++)
        out->days[i].low = (int8_t)v[i];
    if (!json_row(o, end, "precipitation_probability_max", DAYS, 0, 100, &no_byte, v))
        return false;
    for (int i = 0; i < DAYS; i++)
        out->days[i].rain = (uint8_t)v[i];
    if (!json_row(o, end, "wind_speed_10m_max", DAYS, 0, 600, &no_wind, v))
        return false;
    for (int i = 0; i < DAYS; i++)
        out->days[i].wind = wind_byte(v[i]);
    return read_sun(o, end, DAYS, out->days);
}

/* One place of the answer for several. */
static bool read_row(const char *p, const char *end, row_t *out)
{
    int64_t v[2 * STEPS];
    memset(out, 0, sizeof *out);
    if (!json_int(json_find(p, end, "utc_offset_seconds"), end, -54000, 54000, NULL, v))
        return false;
    out->offset = (int32_t)v[0];
    const char *o = json_find(p, end, "hourly");
    if (!read_hours(o, end, 2 * STEPS, v))
        return false;
    out->first = (uint32_t)v[0];
    if (!json_row(o, end, "temperature_2m", 2 * STEPS, -100, 80, NULL, v))
        return false;
    for (int i = 0; i < STEPS; i++)
        out->temperature[i] = (int8_t)v[2 * i];
    if (!json_row(o, end, "weather_code", 2 * STEPS, 0, 99, NULL, v))
        return false;
    for (int i = 0; i < STEPS; i++)
        out->code[i] = (uint8_t)v[2 * i];
    o = json_find(p, end, "daily");
    if (!json_row(o, end, "time", 1, 1, UINT32_MAX - 7 * 86400, NULL, v))
        return false;
    out->day.start = (uint32_t)v[0];
    /* The first hour is in the day, which has up to 25. */
    if (out->first + INT64_C(3600) <= v[0] || out->first >= v[0] + 90000)
        return false;
    return read_sun(o, end, 1, &out->day);
}

/* The answer for `count` places: an array in the order they were asked for, or the object alone
 * when there is one. */
static bool read_rows(const char *p, size_t size, int count, row_t *out)
{
    const char *end = p + size;
    bool many = count > 1;
    if (!json_opens(p, end, many ? '[' : '{'))
        return false;
    p = json_space(p, end);
    for (int i = 0; i < count; i++) {
        if (many)
            p = json_space(p + 1, end); /* Past the bracket or the comma. */
        if (!read_row(p, end, &out[i]))
            return false;
        p = json_space(json_value(p, end, 6), end);
        if (many && *p != (i == count - 1 ? ']' : ','))
            return false;
    }
    return true;
}

static bool read_air(const char *p, size_t size, air_t *out)
{
    static const char *const parts[PARTS] = {"pm2_5", "pm10", "nitrogen_dioxide", "ozone"};
    static const char *const pollen[POLLEN] = {"birch_pollen", "grass_pollen", "mugwort_pollen",
                                               "alder_pollen", "olive_pollen", "ragweed_pollen"};
    const char *end = p + size;
    int64_t v;
    if (!json_whole(p, end))
        return false;
    const char *o = json_find(json_space(p, end), end, "current");
    if (!json_int(json_find(o, end, "time"), end, 1, UINT32_MAX - 7 * 86400, NULL, &v))
        return false;
    out->time = (uint32_t)v;
    if (!json_int(json_find(o, end, "european_aqi"), end, 0, 9999, &no_value, &v))
        return false;
    out->index = (uint16_t)(v > 999 && v != NO_VALUE ? 999 : v);
    for (int i = 0; i < PARTS; i++) {
        if (!json_int(json_find(o, end, parts[i]), end, 0, 60000, &no_value, &v))
            return false;
        out->part[i] = (uint16_t)v;
    }
    for (int i = 0; i < POLLEN; i++) {
        if (!json_int(json_find(o, end, pollen[i]), end, 0, 60000, &no_value, &v))
            return false;
        out->pollen[i] = (uint16_t)v;
    }
    return true;
}

/* Returns how many places there are, 0 to FOUND, or -1. */
static int read_places(const char *p, size_t size, found_t *out)
{
    enum { HIGH = 600000 }; /* From 600 m up a place gets the hills. */
    const char *end = p + size;
    if (!json_whole(p, end) || json_find(json_space(p, end), end, "error"))
        return -1;
    p = json_find(json_space(p, end), end, "results");
    if (!p)
        return 0;
    if (*p != '[')
        return -1;
    int n = 0;
    p = json_space(p + 1, end);
    while (*p != ']' && n < FOUND) {
        found_t *f = &out[n++];
        char country[NAME];
        int64_t north, east, high;
        memset(f, 0, sizeof *f);
        if (!json_string(json_find(p, end, "name"), end, f->place.name, sizeof f->place.name) ||
            !f->place.name[0] || !json_milli(json_find(p, end, "latitude"), end, &north) ||
            !json_milli(json_find(p, end, "longitude"), end, &east) || north < -90000 ||
            north > 90000 || east < -180000 || east > 180000)
            return -1;
        f->place.latitude = (int32_t)north;
        f->place.longitude = (int32_t)east;
        bool hills = json_milli(json_find(p, end, "elevation"), end, &high) && high >= HIGH &&
                     high < 9000000; /* 9999 stands for unknown. */
        f->place.land = hills ? HILLS : CITY;
        json_string(json_find(p, end, "admin1"), end, f->region, REGION - NAME - 1);
        json_string(json_find(p, end, "country"), end, country, sizeof country);
        if (f->region[0] && country[0])
            strcat(f->region, ", ");
        strcat(f->region, country);
        p = json_space(json_value(p, end, 6), end);
        if (*p == ',')
            p = json_space(p + 1, end);
    }
    return n;
}
