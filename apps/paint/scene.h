/* What stands in the gallery while there is no drawing to show. */
#pragma once
#include "sumios.h"

typedef enum { GALLERY_BARE, GALLERY_NO_CARD, GALLERY_UNREADABLE } gallery_scene_t;
void gallery_scene(gfx_surface_t *s, gallery_scene_t what);
