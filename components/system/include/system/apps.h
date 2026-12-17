/* The apps installed on the device. The `apps` partition stays mapped for reading, so names and
 * icons are used where they lie in flash. */
#pragma once

#include "system/catalog.h"

/* Maps the partition and finds the apps. */
void apps_start(void);

const catalog_t *apps_catalog(void);

/* See catalog_install. Flash stands still meanwhile. */
int apps_install(const void *package, uint32_t size, const char **why);

/* Maps app `i` at OS_APP_CODE, and so at OS_APP_DATA, with nothing left of the last one in the
 * cache. Then removes it again. */
void apps_map(int i);
void apps_unmap(void);

/* The package that is mapped, where it stays readable in the view of the partition, or NULL. */
const os_package_t *apps_mapped(void);
