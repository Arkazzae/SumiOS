#include "launcher.h"
#include "desktop.h"
#include "gfx/assets.h"
#include "gfx/color.h"
#include "gfx/shape.h"
#include <string.h>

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
static const struct {
    const char *name;
    const gfx_icon_t *icon;
} apps[] = {
    [COUNTDOWN] = {"Timer", &gfx_icon_clock},
    [STOPWATCH] = {"Stopwatch", &gfx_icon_timer},
    [QR] = {"QR Codes", &qr_icon},
    [SYSTEM] = {"System", &gfx_icon_settings},
    [NOTES] = {"Notes", &gfx_icon_notes},
};

/* Same geometry and grey levels as components/ui/src/launcher.c.
 * Only the first three intervals can reach the glass. */
enum { ONE = 65536 };

static gfx_fx_t along(const uint8_t *values, int distance)
{
    int i = distance / ONE;
    int part = distance % ONE;
    return GFX_FX(values[i]) + (((values[i + 1] - values[i]) * part) >> 8);
}

static void tile(gfx_surface_t *s, int app, int position)
{
    static const uint8_t sizes[] = {72, 50, 38, 34};
    static const uint8_t offsets[] = {0, 69, 121, 165};
    int distance = position < 0 ? -position : position;
    if (distance >= 3 * ONE)
        return;
    gfx_fx_t size = along(sizes, distance);
    gfx_fx_t dx = along(offsets, distance);
    gfx_fx_t x = GFX_FX(120) + (position < 0 ? -dx : dx);
    gfx_fx_t y = GFX_FX(62);
    if (x + size / 2 <= 0 || x - size / 2 >= GFX_FX(GFX_W))
        return;
    int fade = distance < ONE ? distance : ONE;
    int card = 2 + (13 * (ONE - fade) + ONE / 2) / ONE;
    int icon = (11 * fade + ONE / 2) / ONE;
    gfx_round_t box = {x - size / 2, y - size / 2, size, size, size * 6 / 25};
    gfx_round(s, &box, (gfx_ink_t){card, 255});
    gfx_icon(s, apps[app].icon, x, y, size * 29 / 50, (gfx_ink_t){icon, 255});

    int alpha = 255 * (ONE - distance * 11 / 5) / ONE;
    if (alpha > 5) {
        gfx_style_t style = {&gfx_font_inter_17_600, GFX_CENTER, 0, {15, alpha}};
        gfx_text(s, 120, 120, apps[app].name, strlen(apps[app].name), &style);
    }
}

void s3_launcher(gfx_surface_t *surface, unsigned selection, int offset)
{
    /* Borrow the start of the frame for the shell's packed 4-bit layer.
     * Expand backwards so unread pixel pairs are never overwritten. */
    gfx_surface_t layer;
    gfx_surface_init(&layer, surface->pixels, GFX_W, GFX_H, GFX_WHITE4);
    gfx_clear(&layer, 0);
    gfx_style_t status = {&gfx_font_inter_12_600, GFX_LEFT, 0, {11, 255}};
    gfx_text(&layer, 12, 17, "SumiOS", 6, &status);
    status.align = GFX_RIGHT;
    gfx_text(&layer, 228, 17, "RAM", 3, &status);
    enum { COUNT = NOTES - COUNTDOWN + 1 };
    for (int i = -3; i <= 3; ++i) {
        int app = COUNTDOWN + ((int)selection - COUNTDOWN + i + COUNT) % COUNT;
        tile(&layer, app, i * ONE + offset * ONE / S3_TILE_STEP);
    }
    uint16_t grey[16];
    for (unsigned i = 0; i < 16; ++i)
        grey[i] = gfx_grey(i);
    const uint8_t *packed = layer.pixels;
    uint16_t *out = surface->pixels;
    for (int i = GFX_W * GFX_H / 2 - 1; i >= 0; --i) {
        uint8_t pair = packed[i];
        out[2 * i + 1] = grey[pair >> 4];
        out[2 * i] = grey[pair & 15];
    }
}
