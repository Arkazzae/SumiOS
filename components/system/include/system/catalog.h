/* The apps in flash. There is no list of them: each one starts at a page, and its header says how
 * long it is. A package is written with its first word last, so a write that was cut short leaves
 * no app behind, and taken away without an erase.
 *
 * Nothing here knows the device, so it is tested on a computer with a partition in memory. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "package.h"

enum {
    CATALOG_PAGES_MAX = 4, /* Of one app, so that it fits the window it runs from. */
    CATALOG_APPS_MAX = 63, /* More than the partition has pages. */
    CATALOG_SECTOR = 4096, /* What flash erases at a time. */
    CATALOG_HEADER_MIN = offsetof(os_package_t, group), /* The header of the first packages. */
};

typedef struct {
    const uint8_t *flash; /* The pages, readable at all times. */
    uint16_t pages;
    /* Offsets into `flash`, whole sectors for `erase`. Reading `flash` afterwards gives what was
     * written. */
    bool (*erase)(uint32_t at, uint32_t size);
    bool (*write)(uint32_t at, const void *data, uint32_t size);
    /* Or NULL. Called with each package that starts where `erase` or `write` is about to change
     * flash, while it can still be read: whatever points into it has to let go. */
    void (*going)(const os_package_t *p);

    uint8_t count;
    uint8_t first[CATALOG_APPS_MAX]; /* The page each app starts at, in the order of pages. */
} catalog_t;

/* Finds the apps. Where one app is there twice, as after an update that was cut short, the newer
 * version stays and the other is taken away. */
void catalog_scan(catalog_t *c);

static inline const os_package_t *catalog_app(const catalog_t *c, int i)
{
    return (const os_package_t *)(const void *)(c->flash + c->first[i] * OS_APP_PAGE);
}

static inline uint32_t catalog_pages(const os_package_t *p)
{
    return (p->size + OS_APP_PAGE - 1) / OS_APP_PAGE;
}

/* The app with this id, or -1. */
int catalog_find(const catalog_t *c, const char *id);

/* Whether the header of a package that may take `room` bytes can be trusted, when only its first
 * `have` bytes can be read: sizes, offsets, the strings, and the icon and the names, which have to
 * lie in those bytes. Not the checksum. NULL if it can, otherwise why not. */
const char *catalog_check(const os_package_t *p, uint32_t room, uint32_t have);

/* Bytes of the icon and of the names of a package that catalog_check accepted, 0 for none. */
uint32_t catalog_icon_size(const os_package_t *p);
uint32_t catalog_names_size(const os_package_t *p);

/* The name in `language` from the names of a package, or NULL. */
const char *catalog_name_in(const char *names, const char *language);

/* What the app is called in `language`: its own name when the package has none for it. */
const char *catalog_name(const os_package_t *p, const char *language);

/* Gives the next `size` bytes of a package, or NULL if they cannot be read. */
typedef const void *(*catalog_read_t)(void *from, uint32_t size);

/* Writes the package of `size` bytes with checksum `crc` to the pages from `page` on, which no app
 * uses. Erases only the sectors it needs, one at a time, each just before it is written. The first
 * word goes last, once the checksum of what is in flash and catalog_check agree. NULL if the app
 * is there, otherwise why not. The pages are not scanned again. */
const char *catalog_write(catalog_t *c, uint32_t page, uint32_t size, uint32_t crc,
                          catalog_read_t read, void *from);

/* Takes app `i` away by clearing the first word of each of its pages. The first page goes first, so
 * that an app is either whole or gone, and the others after it, so that nothing inside the app is
 * later taken for one. */
void catalog_forget(catalog_t *c, int i);

/* Checks the package and its checksum, writes it to free pages and takes away the version it
 * replaces. Returns the app, or -1 and why not. */
int catalog_install(catalog_t *c, const void *package, uint32_t size, const char **why);

/* Below 0 when version `a` is older than `b`, for apps and the system. Numbers count by value, of
 * any length: "1.10.0" is newer than "1.9.2" and "1.2" the same as "1.2.0". A suffix makes a
 * version older: "1.2.0-alpha.9", "-alpha.10", "-beta.1", "-rc.1", then "1.2.0". */
int catalog_compare(const char *a, const char *b);

/* CRC-32, as zlib computes it. */
uint32_t catalog_crc(uint32_t crc, const void *data, uint32_t size);
