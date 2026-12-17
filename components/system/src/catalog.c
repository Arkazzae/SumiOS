#include "system/catalog.h"

#include <stddef.h>
#include <string.h>

#include "gfx/path.h"

#define CRC_FROM (offsetof(os_package_t, crc) + 4) /* The checksum covers what follows it. */

enum { APP_STRUCT = 24 }; /* Bytes of an os_app_t in the app. */

static bool terminated(const char *s, size_t n)
{
    return s[0] && memchr(s, 0, n);
}

static bool id_ok(const char *id)
{
    if (!terminated(id, sizeof(((os_package_t *)0)->id)))
        return false;
    for (; *id; id++)
        if (!((*id >= 'a' && *id <= 'z') || (*id >= '0' && *id <= '9') || *id == '-'))
            return false;
    return true;
}

/* The icon ends inside [p, end). The format is in gfx/path.h. */
static bool icon_ends(const uint8_t *p, const uint8_t *end)
{
    static const uint8_t group[] = {0, 2, 2, 4};
    while (p < end) {
        unsigned op = *p >> 6, n = *p & 63;
        p++;
        if (op == GFX_PATH_END)
            return n == 0;
        if (op == GFX_PATH_MOVE && n != 1)
            return false;
        if ((size_t)(end - p) < n * group[op])
            return false;
        p += n * group[op];
    }
    return false;
}

const char *catalog_check(const os_package_t *p, uint32_t room)
{
    const uint8_t *bytes = (const uint8_t *)p;
    if (room < sizeof *p || p->magic != OS_PACKAGE_MAGIC)
        return "not an app";
    if (p->format != OS_PACKAGE_FORMAT)
        return "a package format this system does not know";
    if (p->header < sizeof *p || p->size > room || p->size > CATALOG_PAGES_MAX * OS_APP_PAGE)
        return "larger than its room";
    if (p->code < p->header || p->code % 4 || p->code_end < p->code || p->code_end > p->size)
        return "code outside the package";
    uint32_t app = p->app - OS_APP_DATA;
    if (p->app < OS_APP_DATA || app < p->header || app % 4 || app + APP_STRUCT > p->code)
        return "the app's table is not among its constants";
    if (p->icon &&
        (p->icon < p->header || p->icon >= p->code || !icon_ends(bytes + p->icon, bytes + p->code)))
        return "a broken icon";
    if (!id_ok(p->id) || !terminated(p->name, sizeof p->name) ||
        !terminated(p->version, sizeof p->version))
        return "a broken name";
    return NULL;
}

uint32_t catalog_crc(uint32_t crc, const void *data, uint32_t size)
{
    const uint8_t *p = data;
    crc = ~crc;
    while (size--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1));
    }
    return ~crc;
}

static uint32_t number(const char **s)
{
    uint32_t n = 0;
    for (; **s >= '0' && **s <= '9'; (*s)++)
        n = n * 10 + (uint32_t)(**s - '0');
    return n;
}

int catalog_compare(const char *a, const char *b)
{
    for (int part = 0; part < 3; part++) {
        uint32_t x = number(&a), y = number(&b);
        if (x != y)
            return x < y ? -1 : 1;
        a += *a == '.';
        b += *b == '.';
    }
    /* A version with a suffix comes before the same one without. */
    if (!*a || !*b)
        return !*a - !*b;
    return strcmp(a, b);
}

int catalog_find(const catalog_t *c, const char *id)
{
    for (int i = 0; i < c->count; i++)
        if (!strcmp(catalog_app(c, i)->id, id))
            return i;
    return -1;
}

static uint32_t pages_of(uint32_t size)
{
    return (size + OS_APP_PAGE - 1) / OS_APP_PAGE;
}

static void forget(catalog_t *c, int i)
{
    c->erase(c->first[i], pages_of(catalog_app(c, i)->size));
    c->count--;
    memmove(c->first + i, c->first + i + 1, (size_t)(c->count - i));
}

/* Of two copies of one app the newer stays, or the first one if they are the same version. */
static void keep_newer(catalog_t *c)
{
    for (int i = 0; i < c->count; i++) {
        for (int j = i + 1; j < c->count; j++) {
            const os_package_t *a = catalog_app(c, i), *b = catalog_app(c, j);
            if (strcmp(a->id, b->id))
                continue;
            if (catalog_compare(a->version, b->version) < 0) {
                forget(c, i);
                i--;
                break;
            }
            forget(c, j);
            j--;
        }
    }
}

void catalog_scan(catalog_t *c)
{
    c->count = 0;
    for (uint32_t page = 0; page < c->pages && c->count < CATALOG_APPS_MAX;) {
        const os_package_t *p = (const os_package_t *)(const void *)(c->flash + page * OS_APP_PAGE);
        if (catalog_check(p, (c->pages - page) * OS_APP_PAGE)) {
            page++;
            continue;
        }
        c->first[c->count++] = (uint8_t)page;
        page += pages_of(p->size);
    }
    keep_newer(c);
}

/* The first `count` pages in a row that no app uses, or -1. */
static int free_pages(const catalog_t *c, uint32_t count)
{
    uint32_t start = 0;
    for (int i = 0; i <= c->count; i++) {
        uint32_t end = i < c->count ? c->first[i] : c->pages;
        if (end >= start + count)
            return (int)start;
        if (i < c->count)
            start = c->first[i] + pages_of(catalog_app(c, i)->size);
    }
    return -1;
}

int catalog_install(catalog_t *c, const void *package, uint32_t size, const char **why)
{
    const os_package_t *p = package;
    *why = catalog_check(p, size);
    if (!*why && p->size != size)
        *why = "not the size it says";
    if (!*why && catalog_crc(0, (const uint8_t *)package + CRC_FROM, size - CRC_FROM) != p->crc)
        *why = "damaged";
    if (*why)
        return -1;

    int old = catalog_find(c, p->id);
    if (old >= 0 && catalog_app(c, old)->size == size && !memcmp(catalog_app(c, old), p, size))
        return old;
    int page = free_pages(c, pages_of(size));
    if (page < 0) {
        *why = "no room for it";
        return -1;
    }
    uint32_t at = (uint32_t)page * OS_APP_PAGE;
    if (!c->erase((uint32_t)page, pages_of(size)) ||
        !c->write(at + 4, (const uint8_t *)package + 4, size - 4) || !c->write(at, package, 4)) {
        *why = "it could not be written";
        catalog_scan(c);
        return -1;
    }
    if (old >= 0)
        forget(c, old);
    catalog_scan(c);
    return catalog_find(c, p->id);
}
