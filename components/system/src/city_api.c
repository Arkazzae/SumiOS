/* Stable city IDs and offsets shared by both firmware builds. */
#include "shell/cities.h"
#include "sumios/system.h"

const char *os_city_name(int city)
{
    return city_name(os_language(), city);
}

int os_city_offset(int city, int64_t utc)
{
    int64_t minutes = utc / 60 - (utc % 60 < 0);
    if (!city_name(NULL, city) || minutes < INT32_MIN || minutes > INT32_MAX)
        return 0;
    /* The weekday-based rules repeat every 400 years. Keep the start
     * and end of the year in range even at the signed minute limits. */
    const int32_t cycle = 146097 * 1440;
    minutes %= cycle;
    return city_offset(city, (int32_t)(minutes < 0 ? minutes + cycle : minutes));
}

int os_city_find(const char *typed, int from)
{
    return typed ? city_find(os_language(), typed, from) : -1;
}
