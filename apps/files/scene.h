/* What stands under the title while the list is empty or a picture does not show. */
#pragma once
#include "sumios.h"

typedef enum {
    FILES_FOLDER_EMPTY,
    FILES_CARD_EMPTY,
    FILES_NO_CARD,
    FILES_FOLDER_BAD,
    FILES_CARD_BAD,
    FILES_PICTURE_WAITS,
    FILES_PICTURE_BAD,
    FILES_PICTURE_LARGE,
    FILES_PICTURE_FOREIGN,
} files_scene_t;
/* `strip` says that the blue or black strip lies at the bottom. */
void files_scene(gfx_surface_t *s, files_scene_t what, bool strip);
