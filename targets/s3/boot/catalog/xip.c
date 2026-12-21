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
#include "map.h"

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

/* The app window is MMU entries PAGE to PAGE + CATALOG_PAGES_MAX - 1 (256 to
 * 259), shared by the code and data aliases. The system's mapped payload
 * uses entries 16 to 53. Every other entry stays free. */
static const uint8_t *window(uint32_t offset, unsigned pages)
{
    map_app_window(PAGE, offset, pages, CATALOG_PAGES_MAX);
    return (const uint8_t *)OS_APP_DATA;
}

const os_app_t *s3_map_app(unsigned index)
{
    if (index >= S3_APP_COUNT)
        return NULL;
    const os_app_t *app = s3_map_package(&images[index], targets[index].offset, services.count,
                                         window);
    if (app)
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
