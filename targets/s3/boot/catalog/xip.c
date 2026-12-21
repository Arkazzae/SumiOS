/* CPU0 runs from IRAM with interrupts masked. The settings driver restores
 * both caches before returning and leaves this mapping in place. */
#include "xip.h"
#include "app.h"
#include "scan.h"
#include "system/catalog.h"
#include "sumios/system.h"
#include "sumios/files.h"
#include "sumios/devices.h"
#include "sumios/play.h"
#include "sumios/vault.h"
#include "sumios/connect.h"
#include "sumios/weather.h"
#include "sumios/chat.h"
#include "gfx/color.h"
#include "gfx/shape.h"
#include "gfx/path.h"
#include "gfx/text.h"
#include "gfx/number.h"
#include <math.h>
#include "format.h"
#include "decimal.h"
#include "../loader/image.h"
#include "app_bind.h"

#include "../mapper.h"
enum { PAGE = (OS_APP_DATA & 0x1ffffff) / OS_APP_PAGE };
_Static_assert(OS_APP_PAGE == 65536 && OS_APP_DATA == 0x3c000000 + PAGE * OS_APP_PAGE &&
               OS_APP_CODE == 0x42000000 + PAGE * OS_APP_PAGE, "S3 shared MMU window");
_Static_assert(sizeof(os_app_t) == 24, "Xtensa package ABI");

_Static_assert(sizeof targets / sizeof *targets == S3_APP_COUNT &&
               sizeof images / sizeof *images == S3_APP_COUNT, "native package list");

static bool complete;

void s3_catalog_init(void *scratch, void (*send)(const char *))
{
    complete = s3_scan(scratch, send, targets, S3_APP_COUNT);
}

static bool in_code(const os_package_t *p, uintptr_t address)
{
    return address >= OS_APP_CODE + p->code && address < OS_APP_CODE + p->code_end;
}

const os_app_t *s3_map_app(unsigned index)
{
    if (index >= S3_APP_COUNT)
        return NULL;
    uint32_t offset = targets[index].offset;
    const image_t *image = &images[index];
    if (offset < S3_APPS || offset >= S3_END || offset % OS_APP_PAGE ||
        image->size > OS_APP_PAGE)
        return NULL;
    map_flash_pages(PAGE, offset, 1);
    const os_package_t *p = (const os_package_t *)OS_APP_DATA;
    /* Hash exactly the mapping to be executed, using the trusted length
     * even if the package's own length and CRC have been replaced. */
    if (!sha256_matches((const uint8_t *)p, image->size, image->digest) ||
        catalog_check(p, image->size, image->size) || p->size != image->size ||
        p->api != SUMIOS_API || p->needs > services.count)
        return NULL;

    const os_app_t *app = (const os_app_t *)p->app;
    if (app->api != SUMIOS_API || !in_code(p, (uintptr_t)app->open) ||
        !in_code(p, (uintptr_t)app->close) || !in_code(p, (uintptr_t)app->key) ||
        !in_code(p, (uintptr_t)app->draw))
        return NULL;
    *(const os_table_t *volatile *)OS_TABLE_AT = &services;
    return app;
}

#ifdef S3_FLASH_STORE
#include "card/cache.h"

const image_t *s3_package_pin(unsigned index)
{
    return index < S3_APP_COUNT ? &images[index] : NULL;
}

bool s3_package_stage(unsigned index, const uint8_t *bytes)
{
    if (index >= S3_APP_COUNT || !complete)
        return false;
    /* A verified identical package already in flash needs no writes. */
    if (targets[index].offset)
        return s3_map_app(index) != NULL;
    if (!cache_store(index, &images[index], bytes))
        return false;
    targets[index].offset = cache_address(index);
    return s3_map_app(index) != NULL;
}
#endif
