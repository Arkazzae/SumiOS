/* What the file calls of the device decide without a card: which paths are allowed, the dates of
 * files, and the four places for open files. */
#include "../components/system/src/fat.h"
#include "test.h"

static uint16_t fat_date(int year, int month, int day)
{
    return (uint16_t)((year - 1980) << 9 | month << 5 | day);
}

static uint16_t fat_time(int hour, int minute, int second)
{
    return (uint16_t)(hour << 11 | minute << 5 | second / 2);
}

static bool leap(int year)
{
    return (year % 4 == 0 && year % 100) || year % 400 == 0;
}

static int month_days(int year, int month)
{
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return days[month - 1] + (month == 2 && leap(year));
}

/* The same by counting days, slow and obviously right. */
static uint32_t slow_seconds(int year, int month, int day, int hour, int minute, int second)
{
    uint32_t days = (uint32_t)day - 1;
    for (int y = 1970; y < year; y++)
        days += leap(y) ? 366 : 365;
    for (int m = 1; m < month; m++)
        days += (uint32_t)month_days(year, m);
    return days * 86400 + (uint32_t)(hour * 3600 + minute * 60 + second);
}

static void paths(void)
{
    CHECK(path_usable("/"));
    CHECK(path_usable("/notes"));
    CHECK(!path_usable("/vpn"));
    CHECK(!path_usable("/VpN. /wg0.conf"));
    CHECK(!path_usable("/VPN~1/client.ovpn"));
    CHECK(path_usable("/notes/vpn"));
    CHECK(path_usable("/notes/weekend.txt"));
    CHECK(path_usable("/.hidden"));
    CHECK(path_usable("/a/...b"));
    CHECK(path_usable("/zażółć/gęślą jaźń.txt"));
    CHECK(!path_usable(""));
    CHECK(!path_usable("notes"));
    CHECK(!path_usable("/notes/"));
    CHECK(!path_usable("//notes"));
    CHECK(!path_usable("/notes//a"));
    CHECK(!path_usable("/."));
    CHECK(!path_usable("/.."));
    CHECK(!path_usable("/a/./b"));
    CHECK(!path_usable("/a/../b"));
    CHECK(!path_usable("/a/.."));

    char path[OS_PATH_MAX + 2];
    memset(path, 'a', sizeof path);
    path[0] = '/';
    path[OS_PATH_MAX] = 0;
    CHECK(path_usable(path));
    path[OS_PATH_MAX] = 'a';
    path[OS_PATH_MAX + 1] = 0;
    CHECK(!path_usable(path));
}

static void dates(void)
{
    CHECK_EQ(fat_seconds(fat_date(2026, 12, 17), fat_time(14, 5, 0)),
             slow_seconds(2026, 12, 17, 14, 5, 0));
    CHECK_EQ(fat_seconds(fat_date(1981, 1, 1), 0), 347155200);
    /* Every day from 1981 to 2107, the end of FAT, at the last second it can store. */
    int wrong = 0;
    for (int y = 1981; y <= 2107; y++)
        for (int m = 1; m <= 12; m++)
            for (int d = 1; d <= month_days(y, m); d++)
                wrong += fat_seconds(fat_date(y, m, d), fat_time(23, 59, 58)) !=
                         slow_seconds(y, m, d, 23, 59, 58);
    CHECK_EQ(wrong, 0);
    /* A leap day. */
    CHECK_EQ(fat_seconds(fat_date(2028, 3, 1), 0) - fat_seconds(fat_date(2028, 2, 29), 0), 86400);
    /* Written without a clock: what the SDK stores then is 1 January 1980. */
    CHECK_EQ(fat_seconds(fat_date(1980, 1, 1), 0), 0);
    CHECK_EQ(fat_seconds(0, 0), 0);
    CHECK_EQ(fat_seconds(fat_date(2026, 0, 1), 0), 0);
    CHECK_EQ(fat_seconds(fat_date(2026, 13, 1), 0), 0);
}

static void places(void)
{
    uint8_t used = 0;
    for (int i = 0; i < FILES_OPEN; i++)
        CHECK_EQ(place_take(&used), i);
    CHECK_EQ(place_take(&used), -1);
    CHECK_EQ(used, 15);
    used &= (uint8_t) ~(1u << 2);
    CHECK_EQ(place_take(&used), 2);
    CHECK_EQ(place_take(&used), -1);
}

int main(void)
{
    paths();
    dates();
    places();
    TEST_END();
}
