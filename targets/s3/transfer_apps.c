/* A package that came over USB: who may install it, and the install, which
 * makes the owner's Enter on the screen a permit (card/permit.h). */
#include "transfer.h"
#include "card/install.h"
#include "card/permit.h"
#include <string.h>

s3_apps_open_t s3_transfer_says(const char *id, uint32_t size, const uint8_t sha256[32])
{
    return s3_apps_official(id, size, sha256) ? S3_APPS_READY : s3_apps_says(id, sha256);
}

/* The list goes first, because s3_apps_install asks it. Until the store is
 * written, which happens later, a power cut brings the list from before
 * back, and the app asks. */
s3_apps_open_t s3_transfer_install(const char *id, const uint8_t *package, uint32_t size,
                                   const uint8_t *allow)
{
    const os_package_t *p = (const os_package_t *)(const void *)package;
    if (catalog_check(p, size, size) || p->size != size || strcmp(p->id, id) ||
        catalog_crc(0, package + 16, size - 16) != p->crc)
        return S3_APPS_GONE;
    s3_apps_open_t why = s3_apps_runs(p);
    if (why != S3_APPS_READY || !allow)
        return why != S3_APPS_READY ? why : s3_apps_install(package, size);

    uint8_t old[32];
    const os_package_t *there = s3_install_flash(id);
    if (there)
        s3_apps_digest(there, old);
    permit_try_t how;
    if (!permit_try(allow, there ? old : NULL, &how))
        return S3_APPS_FULL;
    why = s3_apps_install(package, size);
    if (why != S3_APPS_READY)
        permit_undo(&how);
    return why;
}
