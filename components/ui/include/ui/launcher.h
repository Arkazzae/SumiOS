/* The launcher: a row of app tiles with the selected one in the middle. */
#pragma once

#include "gfx/path.h"
#include "ui/status.h"
#include "ui/theme.h"

typedef struct {
    const char *name;
    const gfx_icon_t *icon;
} ui_app_t;

typedef struct {
    ui_status_t status;
    const ui_app_t *apps;
    int count;
    /* The app in the middle, in UI_ONE per app. Any value: the row wraps in both directions. */
    ui_frac_t position;
} ui_launcher_t;

void ui_launcher(gfx_surface_t *s, const ui_launcher_t *launcher);
