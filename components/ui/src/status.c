#include "ui/status.h"

#include "battery.h"

enum { FIRST_X = 197, STEP = 16, WIDER = 4 }; /* The Portal's sign takes a step and that. */

int ui_status_room(const ui_status_t *status)
{
    int icons = status->locked + (status->wifi != 0) + status->portal + status->bell;
    return (icons > 1 ? 172 - (icons - 1) * STEP : 172) - status->portal * WIDER;
}

static void bar(gfx_surface_t *s, const ui_status_t *status, unsigned ink, unsigned outline,
                unsigned background)
{
    if (status->battery != UINT8_MAX)
        ui_battery(s, status->battery, ink, outline, background);

    static const gfx_icon_t *const bars[3] = {&gfx_icon_wifi_1, &gfx_icon_wifi_2, &gfx_icon_wifi};
    gfx_style_t text = ui_style(UI_FONT_STATUS, ink, GFX_LEFT);
    label(s, 12, 17, status->left, ui_status_room(status), &text);
    int x = FIRST_X; /* From the battery to the left, with no gap for what is not there. */
    if (status->locked) {
        gfx_icon(s, &gfx_icon_lock, GFX_FX(x), GFX_FX(12), GFX_FX(12), level(ink));
        x -= STEP;
    }
    if (status->wifi) {
        if (status->wifi < 3)
            gfx_icon(s, &gfx_icon_wifi, GFX_FX(x), GFX_FX(12), GFX_FX(13), level(outline));
        const gfx_icon_t *icon = bars[min(status->wifi, 3) - 1];
        gfx_icon(s, icon, GFX_FX(x), GFX_FX(12), GFX_FX(13), level(ink));
        x -= STEP;
    }
    if (status->portal) { /* The window of a browser, with what it shows. */
        box(s, GFX_FX(x - 9), GFX_FX(7), GFX_FX(14), GFX_FX(11), GFX_FX(3), ink);
        box(s, GFX_FX(x - 7), GFX_FX(10), GFX_FX(10), GFX_FX(6), GFX_FX(1), background);
        x -= STEP + WIDER;
    }
    if (status->bell)
        gfx_icon(s, &gfx_icon_bell, GFX_FX(x), GFX_FX(12), GFX_FX(13), level(ink));
}

void ui_status(gfx_surface_t *s, const ui_status_t *status)
{
    bar(s, status, UI_STATUS, UI_OUTLINE, UI_BACKGROUND);
}

void ui_status_light(gfx_surface_t *s, const ui_status_t *status)
{
    bar(s, status, 3, 8, 14);
}
