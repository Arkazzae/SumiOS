/* Drawing many rows at once, for shapes. */
#pragma once

#include "gfx/surface.h"

/* gfx_blend_row on `rows` rows from y, each with the same coverage. The clip and the dirty columns
 * are worked out once. */
void gfx_blend_rows(gfx_surface_t *s, int x, int y, int n, int rows, const uint8_t *cover,
                    gfx_ink_t ink);
