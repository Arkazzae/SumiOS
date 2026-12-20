#include "test.h"
#include "../civil.h"
#include "../app.h"
#include "../preferences.h"
#include "shell/cities.h"
#include "shell/date.h"
#include <string.h>

const char *os_language(void)
{
    return s3_preferences()->language;
}

static void civil(void)
{
    os_time_t t;
    CHECK(!os_time(&t));
    CHECK(!s3_wall_set(0, NULL, 0));
    CHECK(!s3_wall_set(0, NULL, 12));
    CHECK(!s3_wall_set(0, "20260229", 8));
    const char *invalid[] = {"202512312359", "210001010000", "202600011200", "202613011212",
        "202606001200", "202604311200", "202602291200", "2026x1011200", "202601012400",
        "202601012360", "202603290230"};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i)
        CHECK(!s3_wall_set(0, invalid[i], 12));
    CHECK(!os_time(&t));
    CHECK(!s3_wall_set(CITY_COUNT, "202612312359", 12));
    CHECK_EQ(os_city_find("Warsaw", 0), 0);
    CHECK(!os_city_name(CITY_COUNT));
    CHECK_EQ(os_city_find(NULL, 0), -1);
    CHECK_EQ(os_city_offset(0, INT64_MAX), 0);
    int64_t start = INT64_C(4300000000000);
    s3_wall_update(start);
    CHECK(s3_wall_set(0, "202603290159", 12));
    CHECK(os_time(&t));
    CHECK_EQ(t.weekday, 6);
    CHECK_EQ(t.zone, 60);
    s3_wall_update(start + 59999999);
    CHECK(os_time(&t));
    CHECK_EQ(t.second, 59);
    CHECK_EQ(t.hour, 1);
    s3_wall_update(start + 60000000);
    CHECK(os_time(&t));
    CHECK_EQ(t.zone, 120);
    CHECK_EQ(t.hour, 3);
    CHECK_EQ(t.minute, 0);
    CHECK(!s3_wall_set(0, "202603290211", 12));
    CHECK(s3_wall_set(7, NULL, 0));
    CHECK(os_time(&t));
    CHECK_EQ(t.hour, 10);
    CHECK_EQ(t.zone, 540);
    CHECK(s3_wall_set(0, "202610250230", 12));
    CHECK(os_time(&t));
    CHECK_EQ(t.zone, 60);
    CHECK(s3_wall_set(0, "202802292359", 12));
    s3_wall_update(start + 120000000);
    CHECK(os_time(&t));
    CHECK_EQ(t.month, 3);
    CHECK_EQ(t.day, 1);
    CHECK_EQ(t.hour, 0);
    CHECK_EQ(os_zone_offset(INT64_C(1767225600)), 60);
    const int64_t cycle = INT64_C(146097) * 1440;
    CHECK_EQ(os_zone_offset((int64_t)INT32_MAX * 60), os_zone_offset((INT32_MAX - cycle) * 60));
    CHECK_EQ(os_zone_offset((int64_t)INT32_MIN * 60), os_zone_offset((INT32_MIN + cycle) * 60));
    CHECK(s3_adjust(PREF_LANGUAGE, 1));
    CHECK(!strcmp(os_city_name(0), "Warszawa"));
    for (int32_t day = city_days(2026, 1, 1); day < city_days(2100, 1, 1); ++day) {
        date_t date = date_of(day);
        CHECK_EQ(city_days(date.year, date.month, date.day), day);
        CHECK_EQ(date.weekday, (day + 3) % 7);
    }
    s3_wall_forget();
    CHECK(!os_time(&t));
}

static void notice(void)
{
    s3_notice_focus(S3_APP_CLOCK);
    char title[68];
    memset(title, 'x', 62);
    memcpy(title + 62, "ąabc", 6);
    char alert[] = "Time is up", line[] = "00:30";
    os_card(&(os_card_t){title, line, NULL, 0xf81f, 20, 30000020, alert});
    memset(title, 0, sizeof title);
    alert[0] = line[0] = 0;
    const s3_notice_t *n = s3_notice();
    CHECK(n->active && !n->expired);
    CHECK_EQ(strlen(n->title), 62);
    CHECK(!strcmp(n->alert, "Time is up"));
    CHECK(!strcmp(n->line, "00:30"));
    CHECK_EQ(n->colour, 0xf81f);
    CHECK(!s3_notice_tick(30000020));
    s3_notice_focus(S3_APP_CALENDAR);
    os_card(&(os_card_t){.title = "Ferry", .end = 70000000, .alert = "Ferry soon"});
    s3_notice_focus(S3_APP_COUNT);
    CHECK(s3_notice() == n);
    CHECK(!s3_notice_tick(30000019));
    CHECK(s3_notice_tick(30000020));
    CHECK(!s3_notice_tick(30000021));
    CHECK(n->expired && !n->active);
    s3_notice_ack();
    CHECK(!n->expired);
    CHECK(!strcmp(s3_notice()->title, "Ferry"));
    CHECK(s3_notice_tick(70000000));
    s3_notice_ack();
    s3_notice_focus(S3_APP_CLOCK);
    os_card(&(os_card_t){.title = "Untimed"});
    CHECK(s3_notice()->active && !s3_notice_tick(INT64_MAX - 1));
    os_card(&(os_card_t){.end = 2000});
    os_card(NULL);
    CHECK(!n->active);
}

int main(void)
{
    civil();
    notice();
    TEST_END();
}
