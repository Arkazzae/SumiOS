/* The cities, with the summer time rules that apply there from 2026 on. The rules follow the time
 * zone database. Places whose rules depend on a calendar other than the Gregorian one are left
 * out. */
#include "zones.h"

#include <stdbool.h>
#include <string.h>

#include "cardos.h"

enum { NONE, EU, US, AU, NZ, CL, IL, EG, LB };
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
    uint8_t rule;
} city_t;

static const char NAMES[] =
    "Warsaw\0London\0Athens\0New York\0Chicago\0Denver\0Los Angeles\0Tokyo\0Moscow\0Dubai\0"
    "Delhi\0Shanghai\0Sydney\0Auckland\0Honolulu\0Anchorage\0Halifax\0São Paulo\0Reykjavík\0"
    "Lagos\0Johannesburg\0Nairobi\0Cairo\0Jerusalem\0Beirut\0Istanbul\0Tehran\0Kabul\0Karachi\0"
    "Kathmandu\0Dhaka\0Yangon\0Bangkok\0Singapore\0Seoul\0Adelaide\0Darwin\0Brisbane\0Perth\0"
    "Melbourne\0Hobart\0Wellington\0Fiji\0Santiago\0Easter Island\0Buenos Aires\0"
    "Rio de Janeiro\0Montevideo\0Asunción\0La Paz\0Lima\0Bogotá\0Caracas\0Panama\0Mexico City\0"
    "Toronto\0Montreal\0San Francisco\0Seattle\0Phoenix\0St. John’s\0Nuuk\0Azores\0Lisbon\0"
    "Dublin\0Madrid\0Paris\0Berlin\0Amsterdam\0Rome\0Stockholm\0Helsinki\0Kyiv\0Bucharest\0"
    "Riyadh\0Tashkent\0Almaty\0Jakarta\0Hong Kong\0Manila\0Taipei\0Vladivostok\0Noumea\0"
    "Kiritimati\0Samoa\0";
static const city_t CITIES[] = {
    {4, EU},     {0, EU},     {8, EU},     {-20, US},   {-24, US},   {-28, US},   {-32, US},
    {36, NONE},  {12, NONE},  {16, NONE},  {22, NONE},  {32, NONE},  {40, AU},    {48, NZ},
    {-40, NONE}, {-36, US},   {-16, US},   {-12, NONE}, {0, NONE},   {4, NONE},   {8, NONE},
    {12, NONE},  {8, EG},     {8, IL},     {8, LB},     {12, NONE},  {14, NONE},  {18, NONE},
    {20, NONE},  {23, NONE},  {24, NONE},  {26, NONE},  {28, NONE},  {32, NONE},  {36, NONE},
    {38, AU},    {38, NONE},  {40, NONE},  {32, NONE},  {40, AU},    {40, AU},    {48, NZ},
    {48, NONE},  {-16, CL},   {-24, CL},   {-12, NONE}, {-12, NONE}, {-12, NONE}, {-12, NONE},
    {-16, NONE}, {-20, NONE}, {-20, NONE}, {-16, NONE}, {-20, NONE}, {-24, NONE}, {-20, US},
    {-20, US},   {-32, US},   {-32, US},   {-28, NONE}, {-14, US},   {-8, EU},    {-4, EU},
    {0, EU},     {0, EU},     {4, EU},     {4, EU},     {4, EU},     {4, EU},     {4, EU},
    {4, EU},     {8, EU},     {8, EU},     {8, EU},     {12, NONE},  {20, NONE},  {20, NONE},
    {28, NONE},  {32, NONE},  {32, NONE},  {32, NONE},  {40, NONE},  {44, NONE},  {56, NONE},
    {52, NONE},
};

const char *zone_name(int city)
{
    const char *name = NAMES;
    for (; city > 0; city--)
        name += strlen(name) + 1;
    return name;
}

int32_t zone_days(int year, int month, int day)
{
    /* Counted from 1 March, so that the leap day comes last. */
    int y = year - (month <= 2), era = y / 400, of_era = y - era * 400;
    int of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int of_era_days = of_era * 365 + of_era / 4 - of_era / 100 + of_year;
    return era * 146097 + of_era_days - 719468;
}

static int32_t change_at(const change_t *c, int year, int standard, bool utc)
{
    int32_t day = c->day ? zone_days(year, c->month, c->day) : zone_days(year, c->month + 1, 1) - 7;
    day += (c->weekday - (day + 4) % 7 + 7) % 7; /* 1 January 1970 was a Thursday. */
    return day * 1440 + c->minute - (utc ? 0 : standard);
}

int zone_offset(int city, int32_t utc)
{
    const city_t *c = &CITIES[city];
    int standard = c->quarters * 15;
    if (c->rule == NONE)
        return standard;
    int32_t day = (utc + standard) / 1440;
    int year = 1970 + day / 366;
    while (zone_days(year + 1, 1, 1) <= day)
        year++;
    const rule_t *r = &RULES[c->rule];
    int32_t start = change_at(&r->start, year, standard, r->utc);
    int32_t end = change_at(&r->end, year, standard, r->utc);
    bool summer = start < end ? utc >= start && utc < end : utc >= start || utc < end;
    return standard + (summer ? 60 : 0);
}

/* The letters from U+00C0 on, in lower case and without accents. */
static const char LATIN1[] = "aaaaaaaceeeeiiiidnooooo*ouuuuytsaaaaaaaceeeeiiiidnooooo/ouuuuyty";

/* For comparing names. */
static uint32_t fold(uint32_t c)
{
    if (c >= 'A' && c <= 'Z')
        return c + 32;
    return c >= 0xC0 && c <= 0xFF ? (uint32_t)LATIN1[c - 0xC0] : c;
}

int zone_find(const char *typed, int from)
{
    const char *typed_end = typed + strlen(typed);
    for (int city = from; city < CITY_COUNT; city++) {
        const char *name = zone_name(city), *name_end = name + strlen(name), *t = typed;
        uint32_t want;
        while ((want = gfx_utf8(&t, typed_end)) && fold(want) == fold(gfx_utf8(&name, name_end)))
            ;
        if (!want)
            return city;
    }
    return -1;
}
