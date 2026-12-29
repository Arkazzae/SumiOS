#include "test.h"
#include "../civil.h"
#include "../preferences.h"
#include "shell/cities.h"
#include "shell/date.h"
#include <stdio.h>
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
    CHECK(s3_adjust(PREF_LANGUAGE, -1) && s3_adjust(PREF_LANGUAGE, -1)); /* Polish. */
    CHECK(!strcmp(os_city_name(0), "Warszawa"));
    for (int32_t day = city_days(2026, 1, 1); day < city_days(2100, 1, 1); ++day) {
        date_t date = date_of(day);
        CHECK_EQ(city_days(date.year, date.month, date.day), day);
        CHECK_EQ(date.weekday, (day + 3) % 7);
    }
    s3_wall_forget();
    CHECK(!os_time(&t));
}

/* A computer's time, against the clock and the owner's switch. */
static void offer(void)
{
    enum { BUILT = 1797897600 };
    const int64_t day = INT64_C(86400000000), built = INT64_C(1000000) * BUILT, then = built + 3 * day;
    s3_wall_forget();
    s3_wall_update(5000);
    CHECK(s3_wall_automatic());
    CHECK(!s3_wall_offer(built - 1, BUILT));
    CHECK(!s3_wall_offer(INT64_C(4102444800000000), BUILT)); /* 2100. */
    CHECK_EQ(s3_wall_utc(), INT64_MIN);
    CHECK(s3_wall_offer(INT64_C(4102444799999999), BUILT));
    CHECK(s3_wall_offer(built, BUILT)); /* Wrong by years. */
    CHECK_EQ(s3_wall_utc(), built);
    CHECK(s3_wall_offer(then + 123456, BUILT));
    s3_wall_update(1005000);
    CHECK_EQ(s3_wall_utc(), then + 1123456);
    /* Two seconds either way are left alone. */
    CHECK(!s3_wall_offer(then + 3123456, BUILT));
    CHECK(!s3_wall_offer(then - 876544, BUILT));
    CHECK_EQ(s3_wall_utc(), then + 1123456);
    CHECK(s3_wall_offer(then + 3123457, BUILT));
    CHECK(s3_wall_offer(then, BUILT));
    /* Off: a time that is set stays, one that is not is still taken. */
    CHECK(s3_wall_set_automatic(false));
    CHECK(!s3_wall_automatic());
    CHECK(!s3_wall_offer(then + day, BUILT));
    CHECK_EQ(s3_wall_utc(), then);
    s3_wall_forget();
    CHECK(s3_wall_offer(then + day, BUILT));
    CHECK(s3_wall_set_automatic(true));
    CHECK(s3_wall_automatic());
    s3_wall_forget();
    s3_wall_update(0);
}

static void notice(void)
{
    s3_notice_focus("clock");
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
    s3_notice_focus("calendar");
    os_card(&(os_card_t){.title = "Ferry", .end = 70000000, .alert = "Ferry soon"});
    s3_notice_focus(NULL);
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
    s3_notice_focus("clock");
    os_card(&(os_card_t){.title = "Untimed"});
    CHECK(s3_notice()->active && !s3_notice_tick(INT64_MAX - 1));
    os_card(&(os_card_t){.end = 2000});
    os_card(NULL);
    CHECK(!n->active);
    s3_notice_focus(NULL);
    os_card(&(os_card_t){.title = "No app is open"});
    CHECK(!s3_notice()->active);
}

/* A few cards serve any app by its id. */
static void pool(void)
{
    char ids[S3_NOTICES + 1][16];
    for (int i = 0; i <= S3_NOTICES; ++i) {
        memcpy(ids[i], "fifteen-chars-", 14);
        ids[i][14] = (char)('a' + i);
        ids[i][15] = 0;
        s3_notice_focus(ids[i]);
        os_card(&(os_card_t){.title = ids[i], .end = 100 + i, .alert = "Now"});
    }
    /* Each app keeps its own, whatever became of the string it was named
     * by. One app too many has none. */
    memset(ids, 'x', sizeof ids);
    for (unsigned i = 0; i < S3_NOTICES; ++i) {
        CHECK(s3_notice_at(i)->active && !strcmp(s3_notice_owner(i), s3_notice_at(i)->title));
        CHECK_EQ(s3_notice_owner(i)[14], 'a' + (int)i);
    }
    CHECK(!s3_notice_at(S3_NOTICES) && !*s3_notice_owner(S3_NOTICES));
    /* Posting again takes the same card. */
    s3_notice_focus("fifteen-chars-b");
    os_card(&(os_card_t){.title = "Again", .end = 101, .alert = "Now"});
    CHECK(!strcmp(s3_notice_at(1)->title, "Again"));
    /* Only the open app's own end waits until it closes. */
    CHECK(s3_notice_tick(200));
    CHECK(s3_notice_at(0)->expired && s3_notice_at(1)->active && s3_notice_at(3)->expired);
    s3_notice_focus(NULL);
    CHECK(s3_notice_tick(200) && s3_notice_at(1)->expired);
    /* An alert keeps its card until it is dismissed, then it is free. */
    s3_notice_focus("late");
    os_card(&(os_card_t){.title = "Late"});
    CHECK(!s3_notice()->active);
    s3_notice_dismiss(2);
    os_card(&(os_card_t){.title = "Late"});
    CHECK(s3_notice_at(2)->active && !memcmp(s3_notice_owner(2), (char[16]){"late"}, 16));
}

int main(void)
{
    civil();
    offer();
    notice();
    pool();
    TEST_END();
}
