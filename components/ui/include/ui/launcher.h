/* The launcher: a row of app tiles with the selected one in the middle. */
#pragma once

#include "gfx/path.h"
#include "gfx/stream.h"
#include "ui/status.h"
#include "ui/theme.h"

enum {
    UI_LAUNCHER_TILES = 8, /* From three places left of the middle to four right. */
    /* A tile 2.5 places away is off the screen, so a row of 5 apps or more never shows one twice
     * and can wrap. A shorter row ends. */
    UI_LAUNCHER_WRAPS = 5,
};

typedef struct {
    const char *name;
    const gfx_icon_t *icon;
} ui_app_t;

typedef struct {
    ui_status_t status;
    /* Tile 3 is in the middle when `frac` is 0. A tile without a name is not there, as past the
     * end of a row. */
    ui_app_t tiles[UI_LAUNCHER_TILES];
    ui_frac_t frac; /* How far the row has moved from tile 3 towards tile 4, 0 to UI_ONE - 1. */
    /* Optional app IDs, or @games, @emulators, @store and @settings. Unknown IDs use the mono icon. */
    const char *color_ids[UI_LAUNCHER_TILES];
    bool light;
} ui_launcher_t;

void ui_launcher(gfx_surface_t *s, const ui_launcher_t *launcher);
void ui_launcher_scene(gfx_surface_t *s, const ui_launcher_t *launcher, gfx_scene_t *scene);
