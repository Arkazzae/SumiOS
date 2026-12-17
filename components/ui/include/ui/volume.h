/* The volume, a small bar along the top for a moment after a key, over home or an app. */
#pragma once

#include "gfx/surface.h"

/* The black shape the scene cuts out under it. */
gfx_round_t ui_volume_sheet(void);

/* On the white layer. `percent` from 0, silent, to 100. */
void ui_volume(gfx_surface_t *s, unsigned percent);
