#include "launcher.h"
#include "desktop.h"
#include "preferences.h"
#include "gfx/assets.h"
#include "gfx/color.h"
#include "../../components/ui/src/tiles.h"
#include "../../components/ui/src/battery.h"
#include <string.h>

#ifdef S3_BOOT_APPS
#include "home.h"
#include "app.h"
#include "card/apps.h"
#else
/* apps/qr/icon.svg in the same format as the system icons. */
static const uint8_t qr_data[] = {
    65, 27, 52, 194, 27, 38, 33, 33, 38, 27, 52, 27, 129, 95, 27, 194,
    109, 27, 114, 33, 120, 38, 120, 52, 129, 120, 95, 194, 120, 109, 114, 114,
    109, 120, 95, 120, 129, 52, 120, 194, 38, 120, 33, 114, 27, 109, 27, 95,
    65, 53, 94, 131, 94, 94, 94, 53, 53, 53, 65, 136, 52, 194, 136, 38,
    142, 33, 147, 27, 161, 27, 129, 204, 27, 194, 218, 27, 223, 33, 229, 38,
    229, 52, 129, 229, 95, 194, 229, 109, 223, 114, 218, 120, 204, 120, 129, 161,
    120, 194, 147, 120, 142, 114, 136, 109, 136, 95, 65, 162, 94, 131, 203, 94,
    203, 53, 162, 53, 65, 27, 161, 194, 27, 147, 33, 142, 38, 136, 52, 136,
    129, 95, 136, 194, 109, 136, 114, 142, 120, 147, 120, 161, 129, 120, 204, 194,
    120, 218, 114, 223, 109, 229, 95, 229, 129, 52, 229, 194, 38, 229, 33, 223,
    27, 218, 27, 204, 65, 53, 203, 131, 94, 203, 94, 162, 53, 162, 65, 136,
    136, 131, 173, 136, 173, 173, 136, 173, 65, 192, 136, 131, 229, 136, 229, 173,
    192, 173, 65, 136, 192, 131, 173, 192, 173, 229, 136, 229, 65, 192, 192, 131,
    229, 192, 229, 229, 192, 229, 0,
};
static const gfx_icon_t qr_icon = {qr_data};
#endif
static const struct {
    text_t name;
    const gfx_icon_t *icon;
} views[] = {
    [COUNTDOWN] = {TEXT_TIMER, &gfx_icon_clock},
    [STOPWATCH] = {TEXT_STOPWATCH, &gfx_icon_timer},
#ifndef S3_BOOT_APPS
    [QR] = {TEXT_QR_CODES, &qr_icon},
#endif
    [SYSTEM] = {TEXT_SYSTEM, &gfx_icon_settings},
    [PAD] = {TEXT_PAD, &gfx_icon_notes},
};
_Static_assert(sizeof views / sizeof *views == VIEW_END, "every built-in view");

#ifdef S3_BOOT_APPS
void s3_home_app(int index, const char *language, shell_app_t *out)
{
    int i = COUNTDOWN + index;
    if (i >= APPS) {
        library_app_t a = s3_apps_app(i - APPS, language);
        /* Until the shell lists again, an app gone from the library shows
         * without a name and opens nothing. */
        *out = (shell_app_t){a.id ? a.name : "", a.id ? a.english : "", a.icon,
                             a.group == OS_GROUP_GAMES ? SHELL_GAMES : 0, a.id ? a.id : ""};
        return;
    }
    /* Ids no package can have. The home screen keeps cards by them. */
    static const char ids[VIEW_END][LIVE_ID] = {
        [COUNTDOWN] = "!timer", [STOPWATCH] = "!stopwatch", [SYSTEM] = "!view", [PAD] = "!pad",
    };
    *out = (shell_app_t){
        .id = ids[i],
        .name = s3_text_in(language, views[i].name),
        .english = s3_text_in("en", views[i].name),
        .icon = views[i].icon->data,
    };
}

const uint8_t *s3_home_cover(int index, uint8_t *room)
{
    (void)room;
    int i = COUNTDOWN + index;
    return i >= APPS ? s3_apps_cover(i - APPS) : NULL;
}
#endif

void s3_launcher_layer(gfx_surface_t *layer, unsigned selection, int offset, const char *storage,
                       int battery)
{
    gfx_clear(layer, 0);
    gfx_style_t status = {&gfx_font_inter_12_600, GFX_LEFT, 0, {11, 255}};
    gfx_text(layer, 12, 17, "SumiOS", 6, &status);
    status.align = GFX_RIGHT;
    int right = 228;
#if defined(S3_FLASH_STORE) || defined(HOST)
    if (battery >= 0) {
        ui_battery(layer, battery, UI_STATUS, UI_OUTLINE, UI_BACKGROUND);
        right = 201;
    }
#else
    (void)battery;
#endif
    gfx_text(layer, right, 17, storage, strlen(storage), &status);
    int count = VIEW_END - COUNTDOWN;
#ifdef S3_BOOT_APPS
    count += s3_apps_count();
    gfx_icon_t icons[UI_LAUNCHER_TILES];
#endif
    int position = ((int)selection - COUNTDOWN + count) * UI_ONE -
                   offset * UI_ONE / S3_TILE_STEP;
    ui_launcher_t row = {.frac = position % UI_ONE};
    for (int i = 0; i < UI_LAUNCHER_TILES; ++i) {
        int app = COUNTDOWN + (position / UI_ONE + i - 3 + count) % count;
#ifdef S3_BOOT_APPS
        if (app >= APPS) {
            library_app_t a = s3_apps_app(app - APPS, s3_preferences()->language);
            icons[i] = (gfx_icon_t){a.icon};
            row.tiles[i] = (ui_app_t){a.id ? a.name : "", a.icon ? &icons[i] : NULL};
            continue;
        }
#endif
        row.tiles[i] = (ui_app_t){s3_text(views[app].name), views[app].icon};
    }
    ui_launcher_tiles(layer, &row, NULL, NULL);
}

void s3_launcher_expand(gfx_surface_t *surface, const uint8_t *packed)
{
    const gfx_rect_t c = surface->clip;
    uint16_t grey[16];
    for (unsigned i = 0; i < 16; ++i)
        grey[i] = gfx_grey(i);
    /* Backwards, so that a layer under the surface is never overwritten
     * before it is read. */
    for (int y = c.y + c.h - 1; y >= c.y; --y) {
        uint16_t *out = (uint16_t *)(void *)((uint8_t *)surface->pixels + y * surface->stride);
        for (int x = c.x + c.w - 2; x >= c.x; x -= 2) {
            uint8_t pair = packed[(y * GFX_W + x) / 2];
            out[x + 1] = grey[pair >> 4];
            out[x] = grey[pair & 15];
        }
    }
}
