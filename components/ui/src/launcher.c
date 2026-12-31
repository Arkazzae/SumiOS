#include "tiles.h"
#include "sprites.h"
#include <string.h>

int ui_tile_place(const char *id)
{
    if (id)
        for (size_t i = 0; i < sizeof sprites / sizeof *sprites; i++)
            if (!strcmp(id, sprite_ids[i]))
                return (int)i;
    return -1;
}

const gfx_sprite_image_t *ui_tile_art(const char *id)
{
    int i = ui_tile_place(id);
    return i < 0 ? NULL : &sprites[i];
}

void ui_launcher_scene(gfx_surface_t *s, const ui_launcher_t *launcher, gfx_scene_t *scene)
{
    if (launcher->light) {
        gfx_clear(s, 14);
        ui_status_light(s, &launcher->status);
    } else {
        ui_status(s, &launcher->status);
    }
    ui_launcher_tiles(s, launcher, scene, ui_tile_art);
}

void ui_launcher(gfx_surface_t *s, const ui_launcher_t *launcher)
{
    ui_launcher_scene(s, launcher, NULL);
}
