/* Cities to set the time zone by, with their summer time. Times are minutes since 1970 in UTC.
 *
 * Apps keep the numbers of cities, so a number always means the same city. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { CITY_COUNT = 85 };

/* The name in `language`, a code such as "pl", or English. NULL past the last city. */
const char *city_name(const char *language, int city);

/* Minutes ahead of UTC at `utc`, summer time included. */
int city_offset(int city, int32_t utc);

/* The UTC of a local time in the city. A time that the change to summer time skips comes out an
 * hour earlier, and a time that comes twice is the second one. */
int32_t city_utc(int city, int32_t local);

/* The first city from `from` on whose name in `language` or in English starts with `typed`,
 * ignoring case and marks. -1 when there is none. */
int city_find(const char *language, const char *typed, int from);

/* The city to guess first for a country, two capital letters such as "PL". -1 when none is. */
int city_of_country(const char *country);

/* Two cities that always show the same time. */
bool city_same_zone(int a, int b);

/* Days since 1970 of a date, the month from 1. */
int32_t city_days(int year, int month, int day);
