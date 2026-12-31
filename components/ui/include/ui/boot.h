/* The first picture after power on: the wordmark and a bar for the start. */
#pragma once

#include "gfx/surface.h"
#include "ui/theme.h"

/* `progress` from 0 to UI_ONE. */
void ui_boot(gfx_surface_t *s, ui_frac_t progress);

/* The loader can send just these rows after the first frame. */
enum { UI_BOOT_Y = 93, UI_BOOT_ROWS = 4 };
void ui_boot_bar(gfx_surface_t *s, int y, ui_frac_t progress);
