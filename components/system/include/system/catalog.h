/* The apps in the `apps` partition. There is no list of them: each one starts at a page, and its
 * header says how long it is. An app is installed by writing its header last, so an installation
 * that was cut short leaves no app behind.
 *
 * Nothing here knows the device, so it is tested on a computer with a partition in memory. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "package.h"

enum {
    CATALOG_PAGES_MAX = 4, /* Of one app, so that it fits the window it runs from. */
    CATALOG_APPS_MAX = 63, /* More than the partition has pages. */
};

typedef struct {
    const uint8_t *flash; /* The whole partition, readable at all times. */
    uint16_t pages;
    /* Offsets into the partition. Reading `flash` afterwards gives what was written. */
    bool (*erase)(uint32_t page, uint32_t count);
    bool (*write)(uint32_t at, const void *data, uint32_t size);

    uint8_t count;
    uint8_t first[CATALOG_APPS_MAX]; /* The page each app starts at, in the order of pages. */
} catalog_t;

/* Finds the apps. Where one app is there twice, as after an update that was cut short, the newer
 * version stays and the other is erased. */
void catalog_scan(catalog_t *c);

static inline const os_package_t *catalog_app(const catalog_t *c, int i)
{
    return (const os_package_t *)(const void *)(c->flash + c->first[i] * OS_APP_PAGE);
}

/* The app with this id, or -1. */
int catalog_find(const catalog_t *c, const char *id);

/* Whether the header can be trusted with the `room` bytes that follow it: sizes, offsets, the
 * icon and the strings. Not the checksum. NULL if it can, otherwise why not. */
const char *catalog_check(const os_package_t *p, uint32_t room);

/* Checks the package and its checksum, writes it to free pages and erases the version it replaces.
 * Returns the app, or -1 and why not. */
int catalog_install(catalog_t *c, const void *package, uint32_t size, const char **why);

/* Below 0 when version `a` is older than `b`. "1.10.0" is newer than "1.9.2", and "1.2.0-beta.1"
 * older than "1.2.0". */
int catalog_compare(const char *a, const char *b);

/* CRC-32, as zlib computes it. */
uint32_t catalog_crc(uint32_t crc, const void *data, uint32_t size);
