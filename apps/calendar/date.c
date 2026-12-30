/* Days and the rules by which events repeat. Every occurrence is found by arithmetic from the first
 * one, so a rule that began decades ago costs as little as one from today. */
#include "calendar.h"
#include "sumios.h"

static const uint16_t before_month[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};

static bool leap(int year)
{
    return (year % 4 == 0 && year % 100) || year % 400 == 0;
}

/* Leap days in the years 1 to `year`. */
static int32_t leaps(int year)
{
    return year / 4 - year / 100 + year / 400;
}

int cal_month_days(int year, int month)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return days[month - 1] + (month == 2 && leap(year));
}

/* Years from 1 to 9999. */
int32_t cal_day(int year, int month, int day)
{
    int32_t days = 365 * (int32_t)(year - 1970) + leaps(year - 1) - leaps(1969);
    return days + before_month[month - 1] + (month > 2 && leap(year)) + day - 1;
}

void cal_date(int32_t day, int *year, int *month, int *date)
{
    int y = 1970 + (int)(day / 365);
    while (cal_day(y, 1, 1) > day)
        y--;
    while (cal_day(y + 1, 1, 1) <= day)
        y++;
    int32_t left = day - cal_day(y, 1, 1);
    int m = 1;
    while (m < 12 && left >= cal_month_days(y, m))
        left -= cal_month_days(y, m++);
    *year = y;
    *month = m;
    *date = (int)left + 1;
}

int cal_weekday(int32_t day)
{
    return (int)((day % 7 + 7 + 3) % 7);
}

int32_t cal_from_utc(int32_t minute)
{
    return minute + os_zone_offset((int64_t)minute * 60);
}

int32_t cal_to_utc(int32_t minute)
{
    int32_t near = minute - os_zone_offset((int64_t)minute * 60);
    return minute - os_zone_offset((int64_t)near * 60);
}

static int32_t floor_div(int32_t a, int32_t b)
{
    return a / b - (a % b < 0);
}

static int32_t up_to(int32_t n, int32_t step)
{
    return (n + step - 1) / step * step;
}

static int32_t daily(const cal_event_t *e, int32_t first, int32_t day)
{
    int32_t c = first + up_to(day - first, e->interval);
    for (int i = 0; i < 7; i++, c += e->interval)
        if (!e->days || e->days >> cal_weekday(c) & 1)
            return c;
    return NO_DAY;
}

static int32_t weekly(const cal_event_t *e, int32_t first, int32_t day)
{
    int days = e->days ? e->days : 1 << cal_weekday(first);
    int32_t week0 = first - cal_weekday(first), step = 7 * e->interval;
    int32_t week = week0 + up_to(day - cal_weekday(day) - week0, step);
    if (week > day)
        day = week;
    for (int i = 0; i < 2; i++, week += step, day = week)
        for (int32_t c = day; c < week + 7; c++)
            if (days >> cal_weekday(c) & 1)
                return c;
    return NO_DAY;
}

/* Months or years without the date of the first occurrence are left out, as RFC 5545 says. */
static int32_t monthly(const cal_event_t *e, int32_t first, int32_t day, int per)
{
    int y, m, d, y2, m2, d2;
    cal_date(first, &y, &m, &d);
    cal_date(day, &y2, &m2, &d2);
    int32_t step = e->interval * per;
    int32_t k = up_to((y2 - y) * 12 + m2 - m, step);
    for (int i = 0; i < 60; i++, k += step) {
        int32_t month = y * 12 + m - 1 + k;
        int year = (int)(month / 12);
        if (year > 5000)
            break;
        if (d > cal_month_days(year, (int)(month % 12) + 1))
            continue;
        int32_t c = cal_day(year, (int)(month % 12) + 1, d);
        if (c >= day)
            return c;
    }
    return NO_DAY;
}

/* The first day on or after `day` that the rule gives, without exdates and the end. */
static int32_t candidate(const cal_event_t *e, int32_t first, int32_t day)
{
    if (day <= first)
        return first;
    if (e->flags & ODD_RULE)
        return NO_DAY;
    switch (e->freq) {
    case DAILY:
        return daily(e, first, day);
    case WEEKLY:
        return weekly(e, first, day);
    case MONTHLY:
        return monthly(e, first, day, 1);
    case YEARLY:
        return monthly(e, first, day, 12);
    }
    return NO_DAY;
}

bool cal_next(const cal_event_t *e, const int32_t *exdates, int32_t from, int32_t *start)
{
    int32_t first = floor_div(e->start, DAY), time = e->start - first * DAY;
    int32_t day = from > first ? from : first;
    for (int tries = 0; tries <= EXDATES_MAX; tries++) {
        int32_t found = candidate(e, first, day);
        if (found == NO_DAY || (int64_t)found * DAY + time > e->until)
            return false;
        bool excluded = false;
        for (int i = 0; i < e->exdates; i++)
            excluded |= exdates[i] == found;
        if (!excluded) {
            *start = found * DAY + time;
            return true;
        }
        day = found + 1;
    }
    return false;
}
