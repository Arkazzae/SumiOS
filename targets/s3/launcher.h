#pragma once

#include "gfx/surface.h"

/* Full 240 x 135 RGB565 frame. Offset moves the selected tile in pixels. */
enum { S3_TILE_STEP = 69 };
void s3_launcher(gfx_surface_t *surface, unsigned selection, int offset, const char *storage,
                 int battery);
