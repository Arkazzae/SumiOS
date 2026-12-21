#pragma once

#include "sumios/app.h"

void s3_catalog_init(void *scratch, void (*send)(const char *));
/* Remapping invalidates the previous descriptor and all app pointers.
 * The host may call this only after the previous app has closed. */
const os_app_t *s3_map_app(unsigned index);

#ifdef S3_FLASH_STORE
#include "../loader/image.h"
const image_t *s3_package_pin(unsigned index);
bool s3_package_stage(unsigned index, const uint8_t *bytes);
/* Maps the library's pages and finds its apps, after the store has started. */
void s3_library_start(void);
#endif
