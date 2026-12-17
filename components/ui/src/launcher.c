#include "ui/launcher.h"

#include "draw.h"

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

/* `d` is the place of the app relative to the middle. */
static void tile(gfx_surface_t *s, const ui_app_t *app, int32_t d)
{
    int32_t away = d < 0 ? -d : d;
    int32_t focus = max(UI_ONE - away, 0);
    gfx_fx_t z = along(sizes, away), dx = along(offsets, away);
    gfx_fx_t cx = GFX_FX(120) + (d < 0 ? -dx : dx), cy = GFX_FX(MIDDLE_Y);
    /* From card grey to white, and the icon from status grey to black. */
    unsigned tile_level = (unsigned)((34 * UI_ONE + 221 * focus + 17 * UI_ONE / 2) / (17 * UI_ONE));
    unsigned icon_level = (unsigned)((11 * (UI_ONE - focus) + UI_ONE / 2) >> 16);
    box(s, cx - z / 2, cy - z / 2, z, z, z * 6 / 25, tile_level);
    if (app->icon)
        gfx_icon(s, app->icon, cx, cy, z * 29 / 50, level(icon_level));

    int alpha = 255 * (UI_ONE - away * 11 / 5) / UI_ONE;
    if (alpha > 5) {
        gfx_style_t name = ui_style(UI_FONT_APP, UI_FOCUS, GFX_CENTER);
        name.ink.alpha = (uint8_t)alpha;
        label(s, 120, 120, app->name, 216, &name);
    }
}

void ui_launcher(gfx_surface_t *s, const ui_launcher_t *launcher)
{
    ui_status(s, &launcher->status);
    int count = launcher->count;
    if (count <= 0)
        return;
    /* Apps from three places left to four right; the farthest of the two ends goes first, so
     * nearer tiles cover farther ones. */
    int32_t frac = (int32_t)((uint32_t)launcher->position & (UI_ONE - 1));
    int first = (int)((launcher->position - frac) / UI_ONE) - 3;
    for (int left = 0, right = 7; left <= right;) {
        int32_t dl = (left - 3) * UI_ONE - frac, dr = (right - 3) * UI_ONE - frac, d;
        int i;
        if (-dl >= dr) {
            i = left++;
            d = dl;
        } else {
            i = right--;
            d = dr;
        }
        if (d <= -REACH || d >= REACH)
            continue;
        int index = ((first + i) % count + count) % count;
        tile(s, &launcher->apps[index], d);
    }
}
