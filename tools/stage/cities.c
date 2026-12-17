/* The cities of the system, from its own table and texts. They are built into this one file with
 * every name of theirs renamed by a header the Makefile makes from them, so that the texts of an
 * app, which use the same names, do not meet them. */
#include "text.c"

#include "../../components/shell/src/cities.c"
#include "../../components/shell/src/find.c"
#include "cardos.h"

const char *os_city_name(int city)
{
    return city_name(os_language(), city);
}

int os_city_offset(int city, int64_t utc)
{
    int64_t minutes = utc / 60 - (utc % 60 < 0);
    if (!city_name(NULL, city) || minutes < INT32_MIN || minutes > INT32_MAX)
        return 0;
    return city_offset(city, (int32_t)minutes);
}

int os_city_find(const char *typed, int from)
{
    return typed ? city_find(os_language(), typed, from) : -1;
}
