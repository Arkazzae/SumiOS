#pragma once
#include "sumios/app.h"
#include "../loader/image.h"

/* Maps `pages` flash pages from `offset` into the app window and returns
 * where its data alias starts. Zero pages unmap the whole window. */
typedef const uint8_t *(*s3_window_t)(uint32_t offset, unsigned pages);

/* Maps a pinned package of up to CATALOG_PAGES_MAX pages from `offset` and
 * returns its descriptor, or NULL with the window unmapped. The page count
 * comes from the pin, and the SHA-256 covers the pin's size from the first
 * mapped byte. Callbacks must lie in the package's code. */
const os_app_t *s3_map_package(const image_t *pin, uint32_t offset, uint32_t services,
                               s3_window_t window);
