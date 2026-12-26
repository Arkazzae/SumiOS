#pragma once
#include "ui/launcher.h"

/* Tile geometry and type are shared with the native RAM build. The
 * caller owns the status bar and may omit the colour sprite atlas. */
const gfx_sprite_image_t *ui_tile_art(const char *id);
typedef const gfx_sprite_image_t *(*ui_tile_art_t)(const char *id);
void ui_launcher_tiles(gfx_surface_t *s, const ui_launcher_t *launcher, gfx_scene_t *scene,
                       ui_tile_art_t art);
