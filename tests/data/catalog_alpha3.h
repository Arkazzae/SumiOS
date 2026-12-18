/* How 0.1.0-alpha.3 checks a package, copied from its components/system/src/catalog.c without a
 * change but the names. Devices with that version download packages from the store and the card,
 * so a package with a cover has to pass this too. catalog_icon_end has not changed since. */
#pragma once

#include <stddef.h>
#include <string.h>

#include "system/catalog.h"

enum { ALPHA3_APP_STRUCT = 24 };

static bool alpha3_terminated(const char *s, size_t n)
{
    return s[0] && memchr(s, 0, n);
}

static bool alpha3_id_ok(const char *id)
{
    if (!alpha3_terminated(id, sizeof(((os_package_t *)0)->id)))
        return false;
    for (; *id; id++)
        if (!((*id >= 'a' && *id <= 'z') || (*id >= '0' && *id <= '9') || *id == '-'))
            return false;
    return true;
}

/* Where the names at `p` end, if they do before `end`: codes of two lower case letters, names that
 * fit `name`. */
static const uint8_t *alpha3_names_end(const uint8_t *p, const uint8_t *end)
{
    while (p < end && *p) {
        if (end - p < 4 || p[0] < 'a' || p[0] > 'z' || p[1] < 'a' || p[1] > 'z' || p[2])
            return NULL;
        p += 3;
        size_t n = strnlen((const char *)p, (size_t)(end - p));
        if (!n || n >= sizeof(((os_package_t *)0)->name) || n == (size_t)(end - p))
            return NULL;
        p += n + 1;
    }
    return p < end ? p + 1 : NULL;
}

/* Everything but the first word, which is written last. */
static const char *alpha3_check(const os_package_t *p, uint32_t room, uint32_t have)
{
    const uint8_t *bytes = (const uint8_t *)p;
    if (p->format != OS_PACKAGE_FORMAT)
        return "a package format this system does not know";
    if (p->header < CATALOG_HEADER_MIN || p->header > have || p->size > room ||
        p->size > CATALOG_PAGES_MAX * OS_APP_PAGE)
        return "larger than its room";
    if (p->code < p->header || p->code % 4 || p->code_end < p->code || p->code_end > p->size)
        return "code outside the package";
    uint32_t app = p->app - OS_APP_DATA;
    if (p->app < OS_APP_DATA || app < p->header || app % 4 || app + ALPHA3_APP_STRUCT > p->code)
        return "the app's table is not among its constants";
    uint32_t end = p->code < have ? p->code : have, names = os_package_names(p);
    if (p->icon &&
        (p->icon < p->header || p->icon >= end || !catalog_icon_end(bytes + p->icon, bytes + end)))
        return "a broken icon";
    if (!alpha3_id_ok(p->id) || !alpha3_terminated(p->name, sizeof p->name) ||
        !alpha3_terminated(p->version, sizeof p->version) ||
        (names &&
         (names < p->header || names >= end || !alpha3_names_end(bytes + names, bytes + end))))
        return "a broken name";
    return NULL;
}
