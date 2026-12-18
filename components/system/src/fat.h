/* The parts of the file calls that need no card, so they are tested on a computer. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "portal/private.h"
#include "portal/path.h"
#include "sumios/files.h"

enum { FILES_OPEN = 4 }; /* Files and folders an app may have open at a time. */

/* The rules of sumios/files.h: from the root, no empty part, no "." or "..", no / at the end. */
static inline bool path_usable(const char *path)
{
    size_t n = strnlen(path, OS_PATH_MAX + 1);
    if (path[0] != '/' || n > OS_PATH_MAX || (n > 1 && path[n - 1] == '/'))
        return false;
    if (chat_path(path) || portal_vpn_root(path + 1, n - 1) || strchr(path, '\\'))
        return false;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)path[i] < 32)
            return false;
    for (const char *p = path; (p = strchr(p, '/')); p++) {
        size_t dots = strspn(p + 1, ".");
        if (p[1] == '/' || ((dots == 1 || dots == 2) && (p[1 + dots] == '/' || !p[1 + dots])))
            return false;
    }
    return true;
}

/* A date and time as FAT stores them, in seconds since 1970 on the same clock. FAT starts in 1980,
 * and that year means the device did not know the time when it wrote: 0. */
static inline uint32_t fat_seconds(uint16_t date, uint16_t time)
{
    int year = 1980 + (date >> 9), month = date >> 5 & 15, day = date & 31;
    if (year == 1980 || month < 1 || month > 12 || day < 1)
        return 0;
    /* Days since 1 March of year 0, so that the leap day comes last. */
    int y = year - (month <= 2), m = month <= 2 ? month + 9 : month - 3;
    int days = 365 * y + y / 4 - y / 100 + y / 400 + (153 * m + 2) / 5 + day - 1 - 719468;
    return (uint32_t)days * 86400 + (time >> 11) * 3600u + (time >> 5 & 63) * 60u +
           (time & 31) * 2u;
}

/* One place among FILES_OPEN, as a bit in `used`. -1 when all are taken. */
static inline int place_take(uint8_t *used)
{
    for (int i = 0; i < FILES_OPEN; i++) {
        if (!(*used & 1u << i)) {
            *used |= (uint8_t)(1u << i);
            return i;
        }
    }
    return -1;
}
