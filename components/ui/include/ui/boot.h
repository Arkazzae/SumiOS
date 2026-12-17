/* The first picture after power on: the wordmark and a bar for the start. */
#pragma once

#include "gfx/surface.h"
#include "ui/theme.h"

/* `progress` from 0 to UI_ONE. */
void ui_boot(gfx_surface_t *s, ui_frac_t progress);
