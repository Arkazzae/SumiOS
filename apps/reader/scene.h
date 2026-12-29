/* What the app draws while it has nothing to list. */
#pragma once
#include "sumios.h"

typedef enum { SHELF_BARE, SHELF_NO_CARD, SHELF_FULL } shelf_scene_t;
void shelf_scene(gfx_surface_t *s, shelf_scene_t what);
void contents_scene(gfx_surface_t *s); /* Under the title of the contents. */
