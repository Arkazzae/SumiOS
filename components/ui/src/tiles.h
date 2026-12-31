#pragma once
#include "ui/launcher.h"

/* Tile geometry and type are shared with the native RAM build. The
 * caller owns the status bar and may omit the colour sprite atlas. */
const gfx_sprite_image_t *ui_tile_art(const char *id);
/* Its place in the atlas, or -1. The colours for the Store are in the same order. */
int ui_tile_place(const char *id);
/* The tile of an app in a list, `size` px wide around x, y, over `background`: its artwork, or its
 * icon, or the one of the store. */
void ui_app_tile(gfx_surface_t *s, gfx_scene_t *scene, const char *id, const gfx_icon_t *icon, int x,
                 int y, int size, unsigned background);
typedef const gfx_sprite_image_t *(*ui_tile_art_t)(const char *id);
void ui_launcher_tiles(gfx_surface_t *s, const ui_launcher_t *launcher, gfx_scene_t *scene,
                       ui_tile_art_t art);
