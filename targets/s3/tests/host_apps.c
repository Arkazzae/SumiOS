/* The library of the host preview: the built apps partition in memory. A
 * copy of each app is linked into the preview, and opening one runs that
 * copy once its package has passed the gate. */
#include "../boot/catalog/xip.h"
#include "../app.h"
#include "../card/apps.h"
#include "../flash.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_apps.h"

static _Alignas(16) uint8_t flash[S3_LIBRARY_BYTES];

static bool range(uint32_t at, unsigned n)
{
    return at <= sizeof flash && n <= sizeof flash - at && !(at % 4) && !(n % 4);
}

static bool read(uint32_t at, void *out, unsigned n)
{
    if (!range(at, n))
        return false;
    memcpy(out, flash + at, n);
    return true;
}

static bool program(uint32_t at, const void *bytes, unsigned n)
{
    if (!range(at, n))
        return false;
    for (unsigned i = 0; i < n; ++i)
        flash[at + i] &= ((const uint8_t *)bytes)[i];
    return true;
}

static bool erase(uint32_t at)
{
    if (at % S3_SECTOR || !range(at, S3_SECTOR))
        return false;
    memset(flash + at, 0xff, S3_SECTOR);
    return true;
}

/* Opens in the place of any app when set, see large_preview.h. */
extern const os_app_t *host_instead;
const os_app_t *host_instead;

static const os_app_t *map(const image_t *pin, uint32_t address)
{
    if (host_instead)
        return host_instead;
    const os_package_t *p = (const os_package_t *)(const void *)(flash + (address - S3_APPS));
    for (unsigned i = 0; i < sizeof linked / sizeof *linked; ++i)
        if (p->size == pin->size && !strcmp(linked[i].id, p->id))
            return linked[i].app;
    return NULL;
}

static const s3_apps_board_t board = {
    .flash = {flash, S3_LIBRARY_PAGES, read, program, erase},
    .known = known_apps, .known_count = S3_KNOWN, .map = map,
    .memory = s3_app_library_memory, .lent = s3_app_page_lent,
};

void s3_library_start(void (*send)(const char *))
{
    FILE *file = fopen(S3_HOST_APPS, "rb");
    if (!file || fread(flash, 1, sizeof flash, file) != sizeof flash || fclose(file)) {
        fputs("Expected the whole apps partition in " S3_HOST_APPS "\n", stderr);
        exit(1);
    }
    s3_apps_start(&board, UINT16_MAX);
    char line[24];
    int n = snprintf(line, sizeof line, "@apps %d\n", s3_apps_count());
    if (n > 0 && (size_t)n < sizeof line)
        send(line);
}
