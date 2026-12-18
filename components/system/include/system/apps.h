/* The apps on the device: those installed in flash and those in a folder on the microSD card, as
 * library.h describes them. The `apps` partition stays mapped for reading, so names and icons are
 * used where they lie in flash.
 *
 * Whatever writes to flash holds apps_lock. Nothing here runs while an app is mapped: the screen
 * task calls it only with no app open. */
#pragma once

#include "system/catalog.h"
#include "system/library.h"

/* Maps the partition and finds the apps in flash and on the shelf. Reads nothing on the card. */
void apps_start(void);

/* The folder of apps on the card, "/apps" unless a test chooses its own. Kept, not copied. */
void apps_folder(const char *path);

const catalog_t *apps_catalog(void);
const library_t *apps_library(void);

/* For the store. Its task writes into free pages between apps_lock and apps_unlock, during which
 * apps_map waits. The screen task keeps or takes away apps while nothing is written, then calls
 * apps_changed. */
catalog_t *apps_writable(void);
void apps_lock(void);
void apps_unlock(void);

/* After the apps in flash changed other than through this file: finds them again. */
void apps_changed(void);

/* Called often during apps_refresh and apps_open, see library_t. Or NULL. */
void apps_working(void (*working)(const char *id, uint32_t done, uint32_t size));

/* Reads the folder and makes the shelf again if it changed. False when there is no card or no
 * memory for the work. Changes the list. */
bool apps_refresh(void);

/* Makes entry `i` of the library ready to run, copying it from the card if it has to, and gives
 * its index in the catalog. Changes the list when it copies. */
library_open_t apps_open(int i, int *index);

/* The cover of entry `i`, see library_cover. A cover on the card is read into `room` when it is
 * not NULL, which mounts the card and lets it go again. */
const uint8_t *apps_cover(int i, uint8_t *room);

/* Stores which apps were opened last, if that changed, for room on a later copy from the card.
 * Called after an app closed, so that opening one never waits for flash. */
void apps_keep(void);

/* See catalog_install. Flash stands still meanwhile. */
int apps_install(const void *package, uint32_t size, const char **why);

/* Maps app `i` of the catalog at OS_APP_CODE, and so at OS_APP_DATA, with nothing left of the last
 * one in the cache. Then removes it again. */
void apps_map(int i);
void apps_unmap(void);

/* The package that is mapped, where it stays readable in the view of the partition, or NULL. */
const os_package_t *apps_mapped(void);
