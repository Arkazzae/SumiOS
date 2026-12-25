/* The cities and their time: summer time, local times that do not exist or exist twice, and
 * finding a city by the start of its name. */
#include <string.h>

#include "shell/cities.h"
#include "test.h"

#define AT(y, mo, d, h, mi) (city_days(y, mo, d) * 1440 + (h) * 60 + (mi))

static int find(const char *language, const char *typed)
{
    return city_find(language, typed, 0);
}

static void test_names(void)
{
    CHECK(!strcmp(city_name(NULL, 0), "Warsaw"));
    CHECK(!strcmp(city_name("pl", 0), "Warszawa"));
    CHECK(!strcmp(city_name("ru", 0), "Варшава"));
    CHECK(!strcmp(city_name("xx", 0), "Warsaw"));
    CHECK(city_name(NULL, CITY_COUNT - 1));
    CHECK(!city_name(NULL, CITY_COUNT));
    CHECK(!city_name(NULL, -1));
}

static void test_offsets(void)
{
    int warsaw = find(NULL, "Warsaw"), york = find(NULL, "New York"), sydney = find(NULL, "Sydney");
    int kathmandu = find(NULL, "Kathmandu"), tokyo = find(NULL, "Tokyo");
    /* Europe changes at 01:00 UTC on the last Sundays of March and October. */
    CHECK_EQ(city_offset(warsaw, AT(2026, 1, 15, 12, 0)), 60);
    CHECK_EQ(city_offset(warsaw, AT(2026, 3, 29, 0, 59)), 60);
    CHECK_EQ(city_offset(warsaw, AT(2026, 3, 29, 1, 0)), 120);
    CHECK_EQ(city_offset(warsaw, AT(2026, 10, 25, 0, 59)), 120);
    CHECK_EQ(city_offset(warsaw, AT(2026, 10, 25, 1, 0)), 60);
    /* The USA at 02:00 local, on the second Sunday of March and the first of November. */
    CHECK_EQ(city_offset(york, AT(2026, 3, 8, 6, 59)), -300);
    CHECK_EQ(city_offset(york, AT(2026, 3, 8, 7, 0)), -240);
    CHECK_EQ(city_offset(york, AT(2026, 11, 1, 5, 59)), -240);
    CHECK_EQ(city_offset(york, AT(2026, 11, 1, 6, 0)), -300);
    /* The south has summer at the turn of the year. */
    CHECK_EQ(city_offset(sydney, AT(2027, 1, 1, 0, 0)), 660);
    CHECK_EQ(city_offset(sydney, AT(2027, 7, 1, 0, 0)), 600);
    CHECK_EQ(city_offset(kathmandu, AT(2027, 7, 1, 0, 0)), 345);
    CHECK_EQ(city_offset(tokyo, AT(2027, 7, 1, 0, 0)), 540);
}

/* Set by hand, a local time that the change to summer time skips comes out an hour earlier, and
 * one that the change back shows twice is the second of the two. */
static void test_local(void)
{
    int warsaw = find(NULL, "Warsaw"), york = find(NULL, "New York");
    CHECK_EQ(city_utc(warsaw, AT(2026, 7, 1, 12, 0)), AT(2026, 7, 1, 10, 0));
    CHECK_EQ(city_utc(warsaw, AT(2026, 1, 1, 12, 0)), AT(2026, 1, 1, 11, 0));
    /* 02:30 on 29 March 2026 does not exist in Warsaw: the clock shows 01:30. */
    int32_t skipped = city_utc(warsaw, AT(2026, 3, 29, 2, 30));
    CHECK_EQ(skipped, AT(2026, 3, 29, 0, 30));
    CHECK_EQ(skipped + city_offset(warsaw, skipped), AT(2026, 3, 29, 1, 30));
    /* 02:30 on 25 October 2026 comes twice: at 00:30 and at 01:30 UTC. The second is taken. */
    int32_t twice = city_utc(warsaw, AT(2026, 10, 25, 2, 30));
    CHECK_EQ(twice, AT(2026, 10, 25, 1, 30));
    CHECK_EQ(twice + city_offset(warsaw, twice), AT(2026, 10, 25, 2, 30));
    CHECK_EQ(city_utc(york, AT(2026, 3, 8, 2, 30)), AT(2026, 3, 8, 6, 30));
    CHECK_EQ(city_utc(york, AT(2026, 11, 1, 1, 30)), AT(2026, 11, 1, 6, 30));
    /* Every other local time goes there and back, in every city. */
    for (int city = 0; city < CITY_COUNT; city++)
        for (int32_t t = AT(2026, 1, 1, 0, 0); t < AT(2028, 1, 1, 0, 0); t += 97) {
            int32_t utc = city_utc(city, t);
            int32_t back = utc + city_offset(city, utc);
            CHECK(back == t || back == t - 60);
            if (back != t && back != t - 60)
                return;
        }
}

static void test_find(void)
{
    /* Case and marks do not matter, and the English name counts in every language. */
    CHECK(!strcmp(city_name(NULL, find(NULL, "sao")), "São Paulo"));
    CHECK(!strcmp(city_name(NULL, find(NULL, "REYKJAVIK")), "Reykjavík"));
    CHECK(!strcmp(city_name(NULL, find("pl", "stamb")), "Istanbul"));
    CHECK(!strcmp(city_name(NULL, find("pl", "STAMBUŁ")), "Istanbul"));
    CHECK(!strcmp(city_name(NULL, find("pl", "istan")), "Istanbul"));
    CHECK(!strcmp(city_name(NULL, find("pl", "kijow")), "Kyiv"));
    CHECK_EQ(find(NULL, "stamb"), -1);
    CHECK_EQ(find(NULL, "qqq"), -1);
    CHECK_EQ(find(NULL, ""), 0);
    /* The next one from a place on, then none. */
    int first = find(NULL, "s"), next = city_find(NULL, "s", first + 1);
    CHECK(next > first);
    CHECK_EQ(city_find(NULL, "s", CITY_COUNT), -1);
    CHECK_EQ(city_find(NULL, "war", -5), 0);
}

static void test_countries(void)
{
    CHECK_EQ(city_of_country("PL"), 0);
    CHECK(!strcmp(city_name(NULL, city_of_country("US")), "New York"));
    CHECK(!strcmp(city_name(NULL, city_of_country("RU")), "Moscow"));
    /* Halifax and the Azores come first in the table, but are not where most people live. */
    CHECK(!strcmp(city_name(NULL, city_of_country("CA")), "Toronto"));
    CHECK(!strcmp(city_name(NULL, city_of_country("PT")), "Lisbon"));
    CHECK_EQ(city_of_country("XX"), -1);
    CHECK_EQ(city_of_country(""), -1);
    CHECK(city_same_zone(find(NULL, "Warsaw"), find(NULL, "Paris")));
    CHECK(!city_same_zone(find(NULL, "Warsaw"), find(NULL, "Lagos")));
    CHECK(city_same_zone(find(NULL, "New York"), find(NULL, "Toronto")));
}

int main(void)
{
    test_names();
    test_offsets();
    test_local();
    test_find();
    test_countries();
    TEST_END();
}
