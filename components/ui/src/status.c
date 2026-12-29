#include "ui/status.h"

#include "battery.h"

static void bar(gfx_surface_t *s, const ui_status_t *status, unsigned ink, unsigned outline,
                unsigned background)
{
    if (status->battery != UINT8_MAX)
        ui_battery(s, status->battery, ink, outline, background);

    static const gfx_icon_t *const bars[3] = {&gfx_icon_wifi_1, &gfx_icon_wifi_2, &gfx_icon_wifi};
    gfx_style_t text = ui_style(UI_FONT_STATUS, ink, GFX_LEFT);
    label(s, 12, 17, status->left, status->locked ? 156 : 172, &text);
    int x = 197;
    if (status->locked) {
        gfx_icon(s, &gfx_icon_lock, GFX_FX(x), GFX_FX(12), GFX_FX(12), level(ink));
        x -= 16;
    }
    if (!status->wifi)
        return;
    if (status->wifi < 3)
        gfx_icon(s, &gfx_icon_wifi, GFX_FX(x), GFX_FX(12), GFX_FX(13), level(outline));
    const gfx_icon_t *icon = bars[min(status->wifi, 3) - 1];
    gfx_icon(s, icon, GFX_FX(x), GFX_FX(12), GFX_FX(13), level(ink));
}

void ui_status(gfx_surface_t *s, const ui_status_t *status)
{
    bar(s, status, UI_STATUS, UI_OUTLINE, UI_BACKGROUND);
}

void ui_status_light(gfx_surface_t *s, const ui_status_t *status)
{
    bar(s, status, 3, 8, 14);
}
