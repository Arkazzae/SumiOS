/* CPU0 runs from IRAM with interrupts masked. The settings driver restores
 * both caches before returning and leaves this mapping in place. */
#include "xip.h"
#include "app.h"
#include "card/apps.h"
#include "card/permit.h"
#include "store.h"
#ifdef S3_FLASH_STORE
#include "update/official.h"
#endif
#include "sumios/system.h"
#include "sumios/files.h"
#include "sumios/flash.h"
#include "sumios/devices.h"
#include "sumios/play.h"
#include "sumios/vault.h"
#include "sumios/connect.h"
#include "sumios/http.h"
#include "sumios/weather.h"
#include "sumios/chat.h"
#include "sumios/vpn.h"
#include "gfx/color.h"
#include "gfx/shape.h"
#include "gfx/path.h"
#include "gfx/text.h"
#include "gfx/number.h"
#include <math.h>
#include "format.h"
#include "decimal.h"
#include "app_bind.h"
#include "../loader/trial.h"
#include "../mapper.h"
#include "guest/system.h"
#include <string.h>

enum { PAGE = (OS_APP_DATA & 0x1ffffff) / OS_APP_PAGE };
_Static_assert(OS_APP_PAGE == 65536 && OS_APP_DATA == 0x3c000000 + PAGE * OS_APP_PAGE &&
               OS_APP_CODE == 0x42000000 + PAGE * OS_APP_PAGE, "S3 shared MMU window");
_Static_assert(sizeof(os_app_t) == 24, "Xtensa package ABI");

/* Every export has its slot, so an app from the card finds any of them. */
#define EXPORT(name) +1
_Static_assert(S3_SERVICE_SLOTS == 0
#include "exports.h"
               , "a service for every export of the SDK");
#undef EXPORT

/* The app window is MMU entries PAGE to PAGE + CATALOG_PAGES_MAX - 1 (256 to
 * 259), shared by the code and data aliases. The system's mapped payload
 * uses entries 16 to 53 and the library's view 64 to 108. */
static const uint8_t *window(uint32_t offset, unsigned pages)
{
    s3_library_window(PAGE, offset, pages);
    return (const uint8_t *)OS_APP_DATA;
}

static const os_app_t *map(const image_t *pin, uint32_t address)
{
    const os_app_t *app = s3_map_package(pin, address, services.count, window);
    if (app)
        *(const os_table_t *volatile *)OS_TABLE_AT = &services;
    return app;
}

bool s3_library_table(const os_app_t *app)
{
    return s3_map_table((const uint8_t *)OS_APP_DATA, (uint32_t)(uintptr_t)app);
}

#define USED_KEY "apps"
static bool load(uint8_t *used)
{
    memset(used, 0, LIBRARY_PAGES_MAX);
    s3_app_load(S3_SYSTEM_ID, USED_KEY, used, S3_LIBRARY_PAGES);
    return true;
}

static void save(const uint8_t *used)
{
    s3_app_save(S3_SYSTEM_ID, USED_KEY, used, S3_LIBRARY_PAGES);
}

static void progress(void)
{
    s3_watchdog_progress();
}

#ifdef S3_FLASH_STORE
static void offer(void *work, size_t size)
{
    s3_official_card(work, size);
}
#endif

#if S3_VENDOR_BLE
void (*s3_library_rest)(void);
static bool erase(uint32_t at)
{
    if (s3_library_rest)
        s3_library_rest();
    return s3_library_erase(at);
}
#else
#define erase s3_library_erase
#endif

static const s3_apps_board_t board = {
    .flash = {(const uint8_t *)S3_LIBRARY_VIEW, S3_LIBRARY_PAGES, s3_library_read, s3_library_program, erase},
    .known = known_apps, .known_count = S3_KNOWN, .map = map,
#ifdef S3_FLASH_STORE /* Otherwise a test image with the table alone. */
    .listed = s3_official, .named = s3_official_named, .each = s3_official_each, .offer = offer,
#endif
    .says = permit_says, .allowed = permit_has,
    .load = load, .save = save, .working = progress,
    .memory = s3_app_library_memory, .lent = s3_app_page_lent, .random = os_random,
};

void s3_library_start(void (*send)(const char *))
{
    /* For good, like the release's view of the partition. */
    map_flash_pages(S3_LIBRARY_ENTRY, S3_APPS, S3_LIBRARY_PAGES);
    s3_guest_start();
    s3_apps_start(&board, (uint16_t)services.count);
    unsigned n = (unsigned)s3_apps_count();
    char line[] = "@apps 000\n";
    char *p = line + sizeof line - 2;
    do {
        *--p = '0' + n % 10;
        n /= 10;
    } while (n);
    /* The digits moved up against the space. */
    char *to = line + 6;
    while ((*to++ = *p++)) {
    }
    send(line);
}
