#pragma once

#include <stdint.h>

typedef struct {
    int year, month, day; /* The month from 1. */
    int weekday;          /* 0 is Monday. */
} date_t;

/* The date of a day since 1970. */
static inline date_t date_of(int32_t days)
{
    int32_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int month = (int)(mp < 10 ? mp + 3 : mp - 9);
    return (date_t){(int)yoe + era * 400 + (month <= 2), month, (int)(doy - (153 * mp + 2) / 5 + 1),
                    (int)(((days + 3) % 7 + 7) % 7)};
}
