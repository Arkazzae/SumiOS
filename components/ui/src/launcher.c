#include "ui/launcher.h"

#include "draw.h"
#include "gfx/color.h"
#include "sprites.h"

/* Tile size and distance from the middle, for an app 0 to 4 places away. */
static const uint8_t sizes[5] = {72, 50, 38, 34, 34};
static const uint8_t offsets[5] = {0, 69, 121, 165, 207};

enum { MIDDLE_Y = 62, REACH = UI_ONE * 17 / 5 };

/* The table at `away` places, in 1/256 px. */
static gfx_fx_t along(const uint8_t *table, int32_t away)
{
    int k = min(away / UI_ONE, 3);
    int32_t f = min(away - k * UI_ONE, UI_ONE);
    return GFX_FX(table[k]) + (int32_t)(((int64_t)(table[k + 1] - table[k]) * f) >> 8);
}

static const gfx_sprite_image_t *art(const char *id)
{
    if (id)
        for (size_t i = 0; i < sizeof sprites / sizeof *sprites; i++)
            if (!strcmp(id, sprite_ids[i]))
                return &sprites[i];
    return NULL;
}

/* `d` is the place of the app relative to the middle. */
static void tile(gfx_surface_t *s, const ui_app_t *app, int32_t d, gfx_scene_t *scene,
                 const char *id, bool light)
{
    int32_t away = d < 0 ? -d : d;
    int32_t focus = max(UI_ONE - away, 0);
    gfx_fx_t z = along(sizes, away), dx = along(offsets, away);
    gfx_fx_t cx = GFX_FX(120) + (d < 0 ? -dx : dx), cy = GFX_FX(MIDDLE_Y);
    /* From card grey to white, and the icon from status grey to black. */
    unsigned tile_level = (unsigned)((34 * UI_ONE + 221 * focus + 17 * UI_ONE / 2) / (17 * UI_ONE));
    unsigned icon_level = (unsigned)((11 * (UI_ONE - focus) + UI_ONE / 2) >> 16);
    if (light) {
        tile_level = 12 + ((3 * focus + UI_ONE / 2) >> 16);
        icon_level = 3 * (UI_ONE - focus) >> 16;
        if (focus) {
            gfx_fx_t edge = GFX_FX(3) * focus / UI_ONE;
            box(s, cx - z / 2 - edge, cy - z / 2 - edge, z + 2 * edge, z + 2 * edge,
                z * 6 / 25 + edge, 0);
        }
    }
    box(s, cx - z / 2, cy - z / 2, z, z, z * 6 / 25, tile_level);
    const gfx_sprite_image_t *image = art(id);
    if (image && scene && scene->sprite_count < GFX_SPRITES) {
        int size = (z * GFX_SPRITE_SIDE / sizes[0] + 128) >> 8;
        int x = (cx - size * 128 + 128) >> 8, y = (cy - size * 128 + 128) >> 8;
        if (x + size > 0 && x < GFX_W) {
            /* Open a window in the white layer. Dialogs drawn later still cover the art. */
            gfx_rect(s, x, y, size, size, level(0));
            scene->sprites[scene->sprite_count++] =
                (gfx_sprite_t){image, x, y, gfx_grey(tile_level), size};
        }
    } else if (app->icon)
        gfx_icon(s, app->icon, cx, cy, z * 29 / 50, level(icon_level));

    int alpha = 255 * (UI_ONE - away * 11 / 5) / UI_ONE;
    if (alpha > 5) {
        gfx_style_t name = ui_style(UI_FONT_APP, light ? 0 : UI_FOCUS, GFX_CENTER);
        name.ink.alpha = (uint8_t)alpha;
        label(s, 120, 120, app->name, 216, &name);
    }
}

void ui_launcher_scene(gfx_surface_t *s, const ui_launcher_t *launcher, gfx_scene_t *scene)
{
    if (launcher->light) {
        gfx_clear(s, 14);
        ui_status_light(s, &launcher->status);
    } else {
        ui_status(s, &launcher->status);
    }
    /* The farthest of the two ends goes first, so nearer tiles cover farther ones. */
    int32_t frac = launcher->frac;
    for (int left = 0, right = UI_LAUNCHER_TILES - 1; left <= right;) {
        int32_t dl = (left - 3) * UI_ONE - frac, dr = (right - 3) * UI_ONE - frac, d;
        int i;
        if (-dl >= dr) {
            i = left++;
            d = dl;
        } else {
            i = right--;
            d = dr;
        }
        if (launcher->tiles[i].name && d > -REACH && d < REACH)
            tile(s, &launcher->tiles[i], d, scene, launcher->color_ids[i], launcher->light);
    }
}

void ui_launcher(gfx_surface_t *s, const ui_launcher_t *launcher)
{
    ui_launcher_scene(s, launcher, NULL);
}
