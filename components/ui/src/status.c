#include "ui/status.h"

#include "battery.h"

enum { WIFI_X = 197, BELL_X = 181 };

int ui_status_room(const ui_status_t *status)
{
    return status->bell && status->wifi ? 156 : 172;
}

static void bar(gfx_surface_t *s, const ui_status_t *status, unsigned ink, unsigned outline,
                unsigned background)
{
    if (status->battery != UINT8_MAX)
        ui_battery(s, status->battery, ink, outline, background);

    static const gfx_icon_t *const bars[3] = {&gfx_icon_wifi_1, &gfx_icon_wifi_2, &gfx_icon_wifi};
    gfx_style_t text = ui_style(UI_FONT_STATUS, ink, GFX_LEFT);
    label(s, 12, 17, status->left, ui_status_room(status), &text);
    if (status->bell) /* In the place of Wi-Fi while that shows nothing. */
        gfx_icon(s, &gfx_icon_bell, GFX_FX(status->wifi ? BELL_X : WIFI_X), GFX_FX(12), GFX_FX(13),
                 level(ink));
    if (!status->wifi)
        return;
    if (status->wifi < 3)
        gfx_icon(s, &gfx_icon_wifi, GFX_FX(WIFI_X), GFX_FX(12), GFX_FX(13), level(outline));
    const gfx_icon_t *icon = bars[min(status->wifi, 3) - 1];
    gfx_icon(s, icon, GFX_FX(WIFI_X), GFX_FX(12), GFX_FX(13), level(ink));
}

void ui_status(gfx_surface_t *s, const ui_status_t *status)
{
    bar(s, status, UI_STATUS, UI_OUTLINE, UI_BACKGROUND);
}

void ui_status_light(gfx_surface_t *s, const ui_status_t *status)
{
    bar(s, status, 3, 8, 14);
}
