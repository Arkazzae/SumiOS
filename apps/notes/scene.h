/* What stands under the title while the list is empty. */
#pragma once
#include "sumios.h"

typedef enum { NOTES_NONE, NOTES_NO_CARD, NOTES_UNREADABLE } notes_scene_t;
void notes_scene(gfx_surface_t *s, notes_scene_t what);
