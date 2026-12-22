/* Answers of Open-Meteo made up for the test: the winter and the summer day of the design, which
 * the test changes as it needs. */
#pragma once

#include <math.h>
#include <stdarg.h>
#include <stdio.h>

typedef struct {
    long long first, day;  /* UTC of the first hour and of midnight. */
    int offset;            /* Seconds. */
    double rise, set;      /* Hours of the day. 0 for both: null. */
    int hours, days;       /* 48 and 7. */
    int temperature[24], rain[24], code[24], feels, wind;
    int daily[7][5];       /* Code, high, low, rain, wind. */
    int index, part[4], pollen[6]; /* alder, birch, grass, mugwort, ragweed, olive. -1: null */
} made_t;

enum { S = 0, C = 3, R = 61, N = 73, T = 95, F = 45 };

static const made_t winter = {
    .first = 1797944400, .day = 1797894000, .offset = 3600, .rise = 7.98, .set = 15.35,
    .hours = 48, .days = 7,
    .temperature = {5, 5, 4, 4, 3, 3, 3, 2, 2, 1, 1, 0, 0, -1, -1, -2, -2, -2, -1, 0, 0, 1, 1, 1},
    .rain = {15, 30, 55, 90, 95, 90, 80, 70, 60, 55, 40, 35, 40, 60, 70, 75, 60, 40, 20, 10, 5},
    .code = {C, C, C, R, R, R, R, R, R, R, C, C, N, N, N, N, N, C, C, S, S, S, S, S},
    .feels = -4, .wind = 24,
    .daily = {{R, 5, -1, 95, 24}, {S, 1, -2, 10, 12}, {N, 0, -4, 75, 18}, {S, -2, -9, 0, 8},
              {F, -1, -6, 10, 4}, {C, 2, -2, 30, 15}, {R, 6, 1, 85, 31}},
    .index = 47, .part = {28, 41, 24, 38},
};
static const made_t summer = {
    .first = 1782129600, .day = 1782079200, .offset = 7200, .rise = 4.22, .set = 21.35,
    .hours = 48, .days = 7,
    .temperature = {24, 25, 25, 25, 24, 22, 19, 18, 18, 17, 16, 15,
                    15, 14, 14, 15, 17, 19, 21, 22, 23, 24, 25, 25},
    .rain = {0, 0, 0, 10, 45, 85, 90, 60, 20, 5, [22] = 5, 5},
    .code = {S, S, S, C, C, T, T, R, C},
    .feels = 26, .wind = 11,
    .daily = {{T, 25, 14, 90, 11}, {S, 26, 14, 0, 9}, {S, 28, 16, 5, 8}, {C, 24, 17, 30, 14},
              {R, 19, 13, 80, 26}, {F, 20, 11, 10, 5}, {S, 23, 12, 0, 12}},
    .index = 24, .part = {7, 15, 9, 71}, .pollen = {0, 5, 200, 8, 0, 0},
};

typedef struct {
    char text[20481];
    int n;
} text_out_t;

__attribute__((format(printf, 2, 3))) static void add(text_out_t *o, const char *format, ...)
{
    va_list list;
    va_start(list, format);
    o->n += vsnprintf(o->text + o->n, sizeof o->text - (size_t)o->n, format, list);
    va_end(list);
}

static void add_row(text_out_t *o, const char *key, int n, long long (*value)(const made_t *, int),
                    const made_t *m)
{
    add(o, "%s\"%s\":[", o->text[o->n - 1] == '{' ? "" : ",", key);
    for (int i = 0; i < n; i++) {
        long long v = value(m, i);
        add(o, v == -999 ? "%snull" : "%s%lld", i ? "," : "", v);
    }
    add(o, "]");
}

#define ROW_VALUE(name, value)                      \
    static long long name(const made_t *m, int i)   \
    {                                               \
        return value;                               \
    }
ROW_VALUE(at_hour, m->first + i * 3600LL)
ROW_VALUE(at_temperature, m->temperature[i % 24])
ROW_VALUE(at_feels, i ? m->temperature[i % 24] - 4 : m->feels)
ROW_VALUE(at_rain, m->rain[i % 24])
ROW_VALUE(at_code, m->code[i % 24])
ROW_VALUE(at_wind, m->wind - i % 5)
ROW_VALUE(at_day, m->day + i * 86400LL)
ROW_VALUE(at_day_code, m->daily[i][0])
ROW_VALUE(at_high, m->daily[i][1])
ROW_VALUE(at_low, m->daily[i][2])
ROW_VALUE(at_day_rain, m->daily[i][3])
ROW_VALUE(at_day_wind, m->daily[i][4])
ROW_VALUE(at_rise, m->rise || m->set ? at_day(m, i) + (long long)(m->rise * 3600) : -999)
ROW_VALUE(at_set, m->rise || m->set ? at_day(m, i) + (long long)(m->set * 3600) : -999)

static const char *made_forecast(const made_t *m)
{
    static text_out_t o;
    o.n = 0;
    add(&o, "{\"latitude\":54.355087,\"elevation\":9.0,\"utc_offset_seconds\":%d,"
            "\"timezone\":\"Europe/Warsaw\",\"hourly_units\":{\"time\":\"unixtime\"},\"hourly\":{",
        m->offset);
    add_row(&o, "time", m->hours, at_hour, m);
    add_row(&o, "temperature_2m", m->hours, at_temperature, m);
    add_row(&o, "apparent_temperature", m->hours, at_feels, m);
    add_row(&o, "precipitation_probability", m->hours, at_rain, m);
    add_row(&o, "weather_code", m->hours, at_code, m);
    add_row(&o, "wind_speed_10m", m->hours, at_wind, m);
    add(&o, "},\"daily\":{");
    add_row(&o, "time", m->days, at_day, m);
    add_row(&o, "weather_code", m->days, at_day_code, m);
    add_row(&o, "temperature_2m_max", m->days, at_high, m);
    add_row(&o, "temperature_2m_min", m->days, at_low, m);
    add_row(&o, "precipitation_probability_max", m->days, at_day_rain, m);
    add_row(&o, "wind_speed_10m_max", m->days, at_day_wind, m);
    add_row(&o, "sunrise", m->days, at_rise, m);
    add_row(&o, "sunset", m->days, at_set, m);
    add(&o, "}}");
    return o.text;
}

/* The next 24 hours of n places. */
static const char *made_rows(const made_t *m, int n)
{
    static text_out_t o;
    o.n = 0;
    if (n > 1)
        add(&o, "[");
    for (int i = 0; i < n; i++, m++) {
        add(&o, "%s{\"latitude\":1.5,\"utc_offset_seconds\":%d,\"hourly\":{", i ? "," : "",
            m->offset);
        add_row(&o, "time", m->hours, at_hour, m);
        add_row(&o, "temperature_2m", m->hours, at_temperature, m);
        add_row(&o, "weather_code", m->hours, at_code, m);
        add(&o, "},\"daily\":{");
        add_row(&o, "time", m->days, at_day, m);
        add_row(&o, "sunrise", m->days, at_rise, m);
        add_row(&o, "sunset", m->days, at_set, m);
        add(&o, "}}");
    }
    if (n > 1)
        add(&o, "]");
    return o.text;
}

static const char *made_air(const made_t *m)
{
    static const char *const names[] = {
        "european_aqi", "pm2_5",         "pm10",         "nitrogen_dioxide", "ozone",       "alder_pollen",
        "birch_pollen", "grass_pollen", "mugwort_pollen", "ragweed_pollen",   "olive_pollen"};
    static text_out_t o;
    o.n = 0;
    add(&o, "{\"utc_offset_seconds\":%d,\"current\":{\"time\":%lld,\"interval\":3600", m->offset,
        m->first);
    for (int i = 0; i < 11; i++) {
        int v = i ? i < 5 ? m->part[i - 1] : m->pollen[i - 5] : m->index;
        add(&o, v < 0 ? ",\"%s\":null" : ",\"%s\":%d.0", names[i], v);
    }
    add(&o, "}}");
    return o.text;
}
