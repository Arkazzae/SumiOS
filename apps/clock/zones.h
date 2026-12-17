/* Cities of the world and the time there. Times are in minutes since 1970 in UTC. */
#pragma once

#include <stdint.h>

enum { CITY_COUNT = 85 };

const char *zone_name(int city);

/* Minutes ahead of UTC, summer time included. */
int zone_offset(int city, int32_t utc);

/* Days since 1970. */
int32_t zone_days(int year, int month, int day);

/* The first city from `from` on whose name starts with `typed`, ignoring case and accents. -1 when
 * there is none. */
int zone_find(const char *typed, int from);
