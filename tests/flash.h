/* The `apps` partition in memory, and packages to put in it, for the tests of the catalog and the
 * library. Like the real flash it is erased in sectors of 4 KB and written in steps of 256 bytes,
 * and writing only clears bits. Once `budget` steps are used up, the power is gone: nothing more is
 * changed, and the step that was going on is half done. */
#pragma once

#include <stddef.h>
#include <string.h>

#include "gfx/path.h"
#include "system/catalog.h"
#include "test.h"

enum { FLASH_PAGES = 61, FLASH_SIZE = FLASH_PAGES * OS_APP_PAGE, FLASH_STEP = 256 };

static _Alignas(16) uint8_t flash[FLASH_SIZE];
static long budget = -1, steps, erases;
static bool dead;

/* False once the power is gone. */
static bool spend(void)
{
    steps++;
    if (budget < 0)
        return true;
    if (budget > 0) {
        budget--;
        return true;
    }
    return false;
}

static bool flash_erase(uint32_t at, uint32_t size)
{
    CHECK(at % CATALOG_SECTOR == 0 && size % CATALOG_SECTOR == 0 && at + size <= FLASH_SIZE);
    for (uint32_t end = at + size; at < end; at += CATALOG_SECTOR) {
        bool on = spend();
        erases++;
        if (!dead)
            memset(flash + at, 0xff, on ? CATALOG_SECTOR : CATALOG_SECTOR / 2);
        if (!on) {
            dead = true;
            return false;
        }
    }
    return true;
}

static bool flash_write(uint32_t at, const void *data, uint32_t size)
{
    const uint8_t *p = data;
    CHECK(at + size <= FLASH_SIZE);
    for (uint32_t i = 0; i < size; i += FLASH_STEP) {
        bool on = spend();
        uint32_t n = size - i < FLASH_STEP ? size - i : FLASH_STEP;
        n = dead ? 0 : on ? n : n / 2;
        for (uint32_t k = 0; k < n; k++) {
            CHECK(!(p[i + k] & ~flash[at + i + k])); /* No bit goes from 0 to 1. */
            flash[at + i + k] &= p[i + k];
        }
        if (!on) {
            dead = true;
            return false;
        }
    }
    return true;
}

/* The power goes after `cut` steps from now, or not at all for -1. */
static void power(long cut)
{
    budget = cut;
    dead = false;
    steps = 0;
}

/* Computes the checksum again after a change. */
static void seal(uint8_t *package)
{
    os_package_t *p = (os_package_t *)(void *)package;
    p->crc = catalog_crc(0, package + 16, p->size - 16);
}

/* The header of a package without a network section, which is every one here. */
enum { HEADER_BYTES = offsetof(os_package_t, network) };

/* A package with a 9-byte icon, names in Polish and German, constants and code, `size` bytes in
 * all. */
static uint32_t make(uint8_t *out, const char *id, const char *version, uint32_t size, uint8_t fill)
{
    static const char names[] = "pl\0Nazwa\0de\0Name\0";
    static const uint8_t icon[] = {
        GFX_PATH_MOVE << 6 | 1, 10, 10, GFX_PATH_LINE << 6 | 2, 200, 10, 100, 200, GFX_PATH_END};
    os_package_t p = {
        .magic = OS_PACKAGE_MAGIC,
        .format = OS_PACKAGE_FORMAT,
        .header = HEADER_BYTES,
        .size = size,
        .api = 1,
        .needs = 3,
        .app = OS_APP_DATA + 136,
        .icon = HEADER_BYTES,
        .code = 160,
        .code_end = size,
        .group = OS_GROUP_GAMES,
        .names = HEADER_BYTES + 9,
    };
    strcpy(p.id, id);
    strcpy(p.name, "Name");
    strcpy(p.version, version);
    memset(out, fill, size);
    memcpy(out, &p, HEADER_BYTES);
    memcpy(out + HEADER_BYTES, icon, sizeof icon);
    memcpy(out + p.names, names, sizeof names);
    seal(out);
    return size;
}

/* The same with the endings of the files it opens, `bytes` of them with the empty string at the end.
 * They lie after the names, in a longer header's package without a network section. */
static uint32_t make_opener(uint8_t *out, const char *id, const char *version, uint32_t size,
                            uint8_t fill, const char *endings, uint32_t bytes)
{
    enum { MORE = sizeof(os_package_t) - HEADER_BYTES, TAIL = 27 };
    os_package_t p;
    make(out, id, version, size, fill);
    memcpy(&p, out, HEADER_BYTES);
    memmove(out + sizeof p, out + HEADER_BYTES, TAIL);
    p.header = sizeof p;
    p.icon += MORE;
    p.names += MORE;
    p.network = 0;
    p.opens = sizeof p + TAIL;
    p.app = OS_APP_DATA + 240;
    p.code = 264;
    memcpy(out, &p, sizeof p);
    memcpy(out + p.opens, endings, bytes);
    seal(out);
    return size;
}

static bool intact(const catalog_t *c, int i)
{
    const os_package_t *p = catalog_app(c, i);
    return !catalog_check(p, CATALOG_PAGES_MAX * OS_APP_PAGE, p->size) &&
           catalog_crc(0, (const uint8_t *)p + 16, p->size - 16) == p->crc;
}
