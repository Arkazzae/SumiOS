/* The cities, with the summer time rules that apply there from 2026 on. The rules follow the time
 * zone database. Places whose rules depend on a calendar other than the Gregorian one are left
 * out. */
#include "shell/cities.h"

#include <stdbool.h>
#include <string.h>

#include "find.h"
#include "text.h"

enum { NONE, EU, US, AU, NZ, CL, IL, EG, LB, RULE = 15, ASIDE = 16 };
enum { SUNDAY, THURSDAY = 4, FRIDAY, LAST = 0 };

/* The first `weekday` from `day` of `month` on, or the last one of the month. `minute` counts from
 * midnight of that day in standard time, or in UTC. */
typedef struct {
    uint8_t month;
    uint8_t day;
    uint8_t weekday;
    int16_t minute;
} change_t;

typedef struct {
    change_t start, end;
    bool utc;
} rule_t;

/* 8 rules of 14 bytes. */
static const rule_t RULES[] = {
    [EU] = {{3, LAST, SUNDAY, 60}, {10, LAST, SUNDAY, 60}, true},
    [US] = {{3, 8, SUNDAY, 120}, {11, 1, SUNDAY, 60}, false},
    [AU] = {{10, 1, SUNDAY, 120}, {4, 1, SUNDAY, 120}, false},
    [NZ] = {{9, LAST, SUNDAY, 120}, {4, 1, SUNDAY, 120}, false},
    [CL] = {{9, 2, SUNDAY, 240}, {4, 2, SUNDAY, 180}, true},
    [IL] = {{3, 23, FRIDAY, 120}, {10, LAST, SUNDAY, 60}, false},
    [EG] = {{4, LAST, FRIDAY, 0}, {10, LAST, THURSDAY, 1380}, false},
    [LB] = {{3, LAST, SUNDAY, 0}, {10, LAST, SUNDAY, -60}, false},
};

typedef struct {
    int8_t quarters; /* Standard time, in quarters of an hour ahead of UTC. */
    uint8_t rule;    /* With ASIDE when another city of the country is the better guess. */
    char country[3];
    uint16_t name; /* A text_t. */
} city_t;

_Static_assert(TEXT_COUNT <= 65536, "the names of cities are kept in 16 bits");

/* Apps keep the numbers of cities, which are places in this table. So the order never changes, and
 * a new city goes at the end. 85 cities of 8 bytes. */
static const city_t CITIES[] = {
    {4, EU, "PL", TEXT_CITY_WARSAW},
    {0, EU, "GB", TEXT_CITY_LONDON},
    {8, EU, "GR", TEXT_CITY_ATHENS},
    {-20, US, "US", TEXT_CITY_NEW_YORK},
    {-24, US, "US", TEXT_CITY_CHICAGO},
    {-28, US, "US", TEXT_CITY_DENVER},
    {-32, US, "US", TEXT_CITY_LOS_ANGELES},
    {36, NONE, "JP", TEXT_CITY_TOKYO},
    {12, NONE, "RU", TEXT_CITY_MOSCOW},
    {16, NONE, "AE", TEXT_CITY_DUBAI},
    {22, NONE, "IN", TEXT_CITY_DELHI},
    {32, NONE, "CN", TEXT_CITY_SHANGHAI},
    {40, AU, "AU", TEXT_CITY_SYDNEY},
    {48, NZ, "NZ", TEXT_CITY_AUCKLAND},
    {-40, NONE, "US", TEXT_CITY_HONOLULU},
    {-36, US, "US", TEXT_CITY_ANCHORAGE},
    {-16, US | ASIDE, "CA", TEXT_CITY_HALIFAX},
    {-12, NONE, "BR", TEXT_CITY_SAO_PAULO},
    {0, NONE, "IS", TEXT_CITY_REYKJAVIK},
    {4, NONE, "NG", TEXT_CITY_LAGOS},
    {8, NONE, "ZA", TEXT_CITY_JOHANNESBURG},
    {12, NONE, "KE", TEXT_CITY_NAIROBI},
    {8, EG, "EG", TEXT_CITY_CAIRO},
    {8, IL, "IL", TEXT_CITY_JERUSALEM},
    {8, LB, "LB", TEXT_CITY_BEIRUT},
    {12, NONE, "TR", TEXT_CITY_ISTANBUL},
    {14, NONE, "IR", TEXT_CITY_TEHRAN},
    {18, NONE, "AF", TEXT_CITY_KABUL},
    {20, NONE, "PK", TEXT_CITY_KARACHI},
    {23, NONE, "NP", TEXT_CITY_KATHMANDU},
    {24, NONE, "BD", TEXT_CITY_DHAKA},
    {26, NONE, "MM", TEXT_CITY_YANGON},
    {28, NONE, "TH", TEXT_CITY_BANGKOK},
    {32, NONE, "SG", TEXT_CITY_SINGAPORE},
    {36, NONE, "KR", TEXT_CITY_SEOUL},
    {38, AU, "AU", TEXT_CITY_ADELAIDE},
    {38, NONE, "AU", TEXT_CITY_DARWIN},
    {40, NONE, "AU", TEXT_CITY_BRISBANE},
    {32, NONE, "AU", TEXT_CITY_PERTH},
    {40, AU, "AU", TEXT_CITY_MELBOURNE},
    {40, AU, "AU", TEXT_CITY_HOBART},
    {48, NZ, "NZ", TEXT_CITY_WELLINGTON},
    {48, NONE, "FJ", TEXT_CITY_FIJI},
    {-16, CL, "CL", TEXT_CITY_SANTIAGO},
    {-24, CL, "CL", TEXT_CITY_EASTER_ISLAND},
    {-12, NONE, "AR", TEXT_CITY_BUENOS_AIRES},
    {-12, NONE, "BR", TEXT_CITY_RIO_DE_JANEIRO},
    {-12, NONE, "UY", TEXT_CITY_MONTEVIDEO},
    {-12, NONE, "PY", TEXT_CITY_ASUNCION},
    {-16, NONE, "BO", TEXT_CITY_LA_PAZ},
    {-20, NONE, "PE", TEXT_CITY_LIMA},
    {-20, NONE, "CO", TEXT_CITY_BOGOTA},
    {-16, NONE, "VE", TEXT_CITY_CARACAS},
    {-20, NONE, "PA", TEXT_CITY_PANAMA},
    {-24, NONE, "MX", TEXT_CITY_MEXICO_CITY},
    {-20, US, "CA", TEXT_CITY_TORONTO},
    {-20, US, "CA", TEXT_CITY_MONTREAL},
    {-32, US, "US", TEXT_CITY_SAN_FRANCISCO},
    {-32, US, "US", TEXT_CITY_SEATTLE},
    {-28, NONE, "US", TEXT_CITY_PHOENIX},
    {-14, US, "CA", TEXT_CITY_ST_JOHNS},
    {-8, EU, "GL", TEXT_CITY_NUUK},
    {-4, EU | ASIDE, "PT", TEXT_CITY_AZORES},
    {0, EU, "PT", TEXT_CITY_LISBON},
    {0, EU, "IE", TEXT_CITY_DUBLIN},
    {4, EU, "ES", TEXT_CITY_MADRID},
    {4, EU, "FR", TEXT_CITY_PARIS},
    {4, EU, "DE", TEXT_CITY_BERLIN},
    {4, EU, "NL", TEXT_CITY_AMSTERDAM},
    {4, EU, "IT", TEXT_CITY_ROME},
    {4, EU, "SE", TEXT_CITY_STOCKHOLM},
    {8, EU, "FI", TEXT_CITY_HELSINKI},
    {8, EU, "UA", TEXT_CITY_KYIV},
    {8, EU, "RO", TEXT_CITY_BUCHAREST},
    {12, NONE, "SA", TEXT_CITY_RIYADH},
    {20, NONE, "UZ", TEXT_CITY_TASHKENT},
    {20, NONE, "KZ", TEXT_CITY_ALMATY},
    {28, NONE, "ID", TEXT_CITY_JAKARTA},
    {32, NONE, "HK", TEXT_CITY_HONG_KONG},
    {32, NONE, "PH", TEXT_CITY_MANILA},
    {32, NONE, "TW", TEXT_CITY_TAIPEI},
    {40, NONE, "RU", TEXT_CITY_VLADIVOSTOK},
    {44, NONE, "NC", TEXT_CITY_NOUMEA},
    {56, NONE, "KI", TEXT_CITY_KIRITIMATI},
    {52, NONE, "WS", TEXT_CITY_SAMOA},
};

enum { COUNT = sizeof CITIES / sizeof *CITIES };
_Static_assert((int)COUNT == (int)CITY_COUNT, "cities.h counts every city");

const char *city_name(const char *language, int city)
{
    return city >= 0 && city < COUNT ? text_in(language, CITIES[city].name) : NULL;
}

int32_t city_days(int year, int month, int day)
{
    /* Counted from 1 March, so that the leap day comes last. */
    int y = year - (month <= 2), era = y / 400, of_era = y - era * 400;
    int of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int of_era_days = of_era * 365 + of_era / 4 - of_era / 100 + of_year;
    return era * 146097 + of_era_days - 719468;
}

static int32_t change_at(const change_t *c, int year, int standard, bool utc)
{
    int32_t day = c->day ? city_days(year, c->month, c->day) : city_days(year, c->month + 1, 1) - 7;
    day += (c->weekday - (day + 4) % 7 + 7) % 7; /* 1 January 1970 was a Thursday. */
    return day * 1440 + c->minute - (utc ? 0 : standard);
}

static int standard(int city)
{
    return CITIES[city].quarters * 15;
}

int city_offset(int city, int32_t utc)
{
    int rule = CITIES[city].rule & RULE;
    if (rule == NONE)
        return standard(city);
    int32_t day = (utc + standard(city)) / 1440;
    int year = 1970 + day / 366;
    while (city_days(year + 1, 1, 1) <= day)
        year++;
    const rule_t *r = &RULES[rule];
    int32_t start = change_at(&r->start, year, standard(city), r->utc);
    int32_t end = change_at(&r->end, year, standard(city), r->utc);
    bool summer = start < end ? utc >= start && utc < end : utc >= start || utc < end;
    return standard(city) + (summer ? 60 : 0);
}

int32_t city_utc(int city, int32_t local)
{
    return local - city_offset(city, local - standard(city));
}

int city_find(const char *language, const char *typed, int from)
{
    for (int city = from < 0 ? 0 : from; city < COUNT; city++)
        if (find_starts(city_name(language, city), typed) ||
            find_starts(city_name(NULL, city), typed))
            return city;
    return -1;
}

int city_of_country(const char *country)
{
    for (int city = 0; city < COUNT; city++)
        if (!(CITIES[city].rule & ASIDE) && !strcmp(CITIES[city].country, country))
            return city;
    return -1;
}

bool city_same_zone(int a, int b)
{
    return CITIES[a].quarters == CITIES[b].quarters &&
           (CITIES[a].rule & RULE) == (CITIES[b].rule & RULE);
}
