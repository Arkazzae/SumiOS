#pragma once
#include "sumios/app.h"
#include "../loader/image.h"

/* The apps partition, in whole pages. */
enum { S3_APPS = 0x530000, S3_END = 0x800000 };

/* Maps `pages` flash pages from `offset` into the app window and returns
 * where its data alias starts. Zero pages unmap the whole window. */
typedef const uint8_t *(*s3_window_t)(uint32_t offset, unsigned pages);

/* Maps an official package of up to CATALOG_PAGES_MAX pages from `offset` and
 * returns its descriptor, or NULL with the window unmapped. The page count
 * comes from the pin, and the SHA-256 covers the pin's size from the first
 * mapped byte. Callbacks must lie in the package's code. */
const os_app_t *s3_map_package(const image_t *pin, uint32_t offset, uint32_t services,
                               s3_window_t window);

/* Whether the package that is mapped at `base` has an os_app_t at `address` of
 * the data window. It gets the checks of the one that the header names: inside
 * the constants, for this interface, callbacks in the code. The address may be
 * anything, as it comes from the app while it runs. */
bool s3_map_table(const uint8_t *base, uint32_t address);
