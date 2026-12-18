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

/* The folder of apps on the card, "/apps" unless a test chooses its own, of at most 63 bytes.
 * Kept, not copied. */
void apps_folder(const char *path);

/* Whether `path` on the card is the folder or lies in it, with letter case ignored as the card
 * does. */
bool apps_holds(const char *path);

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

/* Called often during apps_look_end and apps_open, see library_t. Or NULL. */
void apps_working(void (*working)(const char *id, uint32_t done, uint32_t size));

/* A look at the folder: the card is read on a task of its own, while the caller goes on, and the
 * shelf is made again from what it found on the caller's task with flash alone, see library_look.
 * Start returns false when a look runs already or there is no memory for one, and calls `done` from
 * the other task once the card is read. A look and a cover read share the same file handles,
 * so neither starts while the other is running. */
bool apps_look_start(void (*done)(void));
bool apps_looking(void);   /* From the start until apps_look_end. */
bool apps_look_done(void); /* The card is read: apps_look_end does not wait. */
void apps_look_wait(void);
void apps_look_drop(void); /* Waits for the card and forgets what the look found. */

/* Makes the shelf again if the folder changed. Whether the look found a card, whether the list
 * changed, and whether another look is due because the list changed while this one ran. */
bool apps_look_end(bool *changed, bool *again);

/* Makes entry `i` of the library ready to run, copying it from the card if it has to, and gives
 * its index in the catalog. Changes the list when it copies. */
library_open_t apps_open(int i, int *index);

/* Read a cover on the card in the background. Poll from the screen task: true while busy, then
 * give the cover to `show` if the list still matches, and free it. Drop waits and frees it too. */
void apps_cover_start(int i, void (*done)(void));
bool apps_cover_busy(void (*show)(int i, const uint8_t *cover));
void apps_cover_drop(void);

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
