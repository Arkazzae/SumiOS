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
    uint16_t taken; /* Of those, the ones at the start that are not for apps now. */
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
 * lie in those bytes. The cover only has to lie between the header and the code, as it is read
 * from the file later. Not the checksum. NULL if it can, otherwise why not. */
const char *catalog_check(const os_package_t *p, uint32_t room, uint32_t have);

/* Whether the package has a cover that lies between its header and its code. */
bool catalog_cover_ok(const os_package_t *p);

/* Where the icon at `p` ends, if it does before `end`, else NULL. The format is in gfx/path.h. */
const uint8_t *catalog_icon_end(const uint8_t *p, const uint8_t *end);

/* Bytes of the icon and of the names of a package that catalog_check accepted, 0 for none. */
uint32_t catalog_icon_size(const os_package_t *p);
uint32_t catalog_names_size(const os_package_t *p);

/* Bytes of the endings at `opens` with the empty string that ends them, or 0 when they break a rule
 * of tools/apps/opens.py or go on past `room`. */
uint32_t catalog_opens_size(const char *opens, uint32_t room);

/* The endings of the files the package opens for other apps, or NULL when it names none. Broken ones
 * count as none, as an app runs as well without them. `have` is as for catalog_check, which has
 * accepted the package. */
const char *catalog_opens(const os_package_t *p, uint32_t have);

/* The name in `language` from the names of a package, or NULL. */
const char *catalog_name_in(const char *names, const char *language);

/* What the app is called in `language`: its own name when the package has none for it. */
const char *catalog_name(const os_package_t *p, const char *language);

/* The first of `count` pages in a row that no app uses, or -1 and the most there are in `most`. */
int catalog_room(const catalog_t *c, uint32_t count, uint32_t *most);

/* A package being written, in pieces as they come, to pages that no app uses. The first word of
 * every page waits until all of it is there. Without it no page starts an app, whatever the bytes
 * are, so an unfinished package neither shows nor takes the place of an app that is there. */
typedef struct {
    uint32_t at, size, done, sum;
    uint32_t first[CATALOG_PAGES_MAX];
} catalog_writer_t;

static inline void catalog_write_start(catalog_writer_t *w, uint32_t page, uint32_t size)
{
    *w = (catalog_writer_t){.at = page * OS_APP_PAGE, .size = size};
}

/* Writes the next `n` bytes of the package. Each sector is erased just before the first byte goes
 * into it, one at a time. NULL if they are written, otherwise why not. */
const char *catalog_write(catalog_t *c, catalog_writer_t *w, const void *bytes, uint32_t n);

/* Writes the words that waited once every byte is there, and the checksum of what is in flash and
 * catalog_check agree. The one that makes it an app goes last. NULL if the app is there, otherwise
 * why not. The pages are not scanned again. */
const char *catalog_write_end(catalog_t *c, catalog_writer_t *w);

/* After a package was written at `page`: takes away the other version of its app and finds the
 * apps again. Returns the new one. */
int catalog_keep(catalog_t *c, uint32_t page);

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
