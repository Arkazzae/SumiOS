/* The checks of one app launch, apart from the MMU so that a host test can
 * run them over a flash image in memory. */
#include "map.h"
#include "system/catalog.h"

enum { TABLE = 24 }; /* Bytes of an os_app_t in a package. */

static bool in_code(const os_package_t *p, uint32_t address)
{
    return address >= OS_APP_CODE + p->code && address < OS_APP_CODE + p->code_end;
}

/* An os_app_t as the package's 32-bit words: api, memory, open, close, key
 * and draw. */
static bool callable(const os_package_t *p, const uint32_t *app)
{
    return app[0] == SUMIOS_API && in_code(p, app[2]) && in_code(p, app[3]) && in_code(p, app[4]) &&
           in_code(p, app[5]);
}

const os_app_t *s3_map_package(const image_t *pin, uint32_t offset, uint32_t services,
                               s3_window_t window)
{
    /* Bound the pin before using it: whole pages inside the partition. */
    uint32_t pages = pin->size / OS_APP_PAGE + (pin->size % OS_APP_PAGE != 0);
    if (pin->size < CATALOG_HEADER_MIN || pages > CATALOG_PAGES_MAX || offset < S3_APPS ||
        offset >= S3_END || offset % OS_APP_PAGE || pages > (S3_END - offset) / OS_APP_PAGE) {
        window(0, 0);
        return NULL;
    }
    const uint8_t *base = window(offset, pages);
    const os_package_t *p = (const os_package_t *)base;
    /* Hash exactly the mapping to be executed, using the trusted length
     * even if the package's own length and CRC have been replaced. */
    if (!sha256_matches(base, pin->size, pin->digest) ||
        catalog_check(p, pin->size, pin->size) || p->size != pin->size ||
        p->api != SUMIOS_API || p->needs > services) {
        window(0, 0);
        return NULL;
    }
    /* catalog_check placed it in the constants. */
    const uint32_t *app = (const uint32_t *)(base + (p->app - OS_APP_DATA));
    if (!callable(p, app)) {
        window(0, 0);
        return NULL;
    }
    return (const os_app_t *)app;
}

bool s3_map_table(const uint8_t *base, uint32_t address)
{
    const os_package_t *p = (const os_package_t *)base;
    uint32_t at = address - OS_APP_DATA;
    /* Where it lies comes first: nothing else of the address is known. */
    return address >= OS_APP_DATA && at % 4 == 0 && at >= p->header && at < p->code &&
           p->code - at >= TABLE && callable(p, (const uint32_t *)(base + at));
}
