/* The six hourly forecasts from Open-Meteo. Check the whole reply before replacing a forecast. */
#include "system/forecast.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

bool forecast_place(const os_place_t *p)
{
    return p && p->name[0] && memchr(p->name, 0, sizeof p->name) &&
           p->latitude >= -90000 && p->latitude <= 90000 &&
           p->longitude >= -180000 && p->longitude <= 180000;
}

static bool event(void *arg, const json_t *j, json_kind_t kind, const char *text, size_t n)
{
    (void)n;
    forecast_reader_t *r = arg;
    if (j->depth != 3 || strcmp(j->key[1], "hourly"))
        return true;
    static const char *const keys[] = {
        "time", "temperature_2m", "precipitation_probability", "weather_code"};
    int field = 0;
    while (field < 4 && strcmp(j->key[2], keys[field]))
        field++;
    if (field == 4)
        return true;
    int i = r->count[field];
    if (kind != JSON_NUMBER || i >= OS_WEATHER_HOURS || j->index[3] != i)
        return false;
    r->count[field]++;
    os_hour_t *h = &r->result.hours[i];
    if (field == 1) {
        double t = strtod(text, NULL);
        if (!isfinite(t) || t < -100 || t > 80)
            return false;
        h->temperature = (int8_t)lround(t);
        return true;
    }
    uint32_t v;
    if (!json_whole(text, field == 0 ? UINT32_MAX : 100, &v))
        return false;
    if (!field) {
        if (!v || v % 3600 || v > UINT32_MAX - OS_WEATHER_HOURS * 3600)
            return false;
        if (!i)
            r->result.first = v;
        return v == r->result.first + (uint32_t)i * 3600;
    }
    if (field == 2)
        h->rain = (uint8_t)v;
    else if (v < 100)
        h->code = (uint8_t)v;
    else
        return false;
    return true;
}

void forecast_start(forecast_reader_t *r, const os_place_t *place)
{
    memset(r, 0, sizeof *r);
    r->result.place = *place;
    json_start(&r->json, event, r);
}

bool forecast_feed(void *r, const uint8_t *bytes, size_t n)
{
    return json_feed(&((forecast_reader_t *)r)->json, bytes, n);
}

bool forecast_end(forecast_reader_t *r)
{
    for (int i = 0; i < 4; i++)
        if (r->count[i] != OS_WEATHER_HOURS)
            return false;
    return json_end(&r->json);
}
