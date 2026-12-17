#include "ui/status.h"

#include "draw.h"

static void battery(gfx_surface_t *s, unsigned percent)
{
    gfx_fx_t fill = GFX_FX(13) * (gfx_fx_t)min((int)percent, 100) / 100;
    box(s, GFX_FX(209), GFX_FX(8), GFX_FX(17), GFX_FX(9), GFX_FX(3), UI_OUTLINE);
    box(s, GFX_FX(210), GFX_FX(9), GFX_FX(15), GFX_FX(7), GFX_FX(2.2), UI_BACKGROUND);
    box(s, GFX_FX(211), GFX_FX(10), max(fill, GFX_FX(2)), GFX_FX(5), GFX_FX(1.4), UI_STATUS);
    box(s, GFX_FX(227), GFX_FX(11), GFX_FX(1.6), GFX_FX(3), GFX_FX(0.6), UI_OUTLINE);
}

void ui_status(gfx_surface_t *s, const ui_status_t *status)
{
    static const gfx_icon_t *const bars[3] = {&gfx_icon_wifi_1, &gfx_icon_wifi_2, &gfx_icon_wifi};
    gfx_style_t text = ui_style(UI_FONT_STATUS, UI_STATUS, GFX_LEFT);
    label(s, 12, 17, status->left, 172, &text);
    battery(s, status->battery);
    if (!status->wifi)
        return;
    if (status->wifi < 3)
        gfx_icon(s, &gfx_icon_wifi, GFX_FX(197), GFX_FX(12), GFX_FX(13), level(UI_OUTLINE));
    const gfx_icon_t *icon = bars[min(status->wifi, 3) - 1];
    gfx_icon(s, icon, GFX_FX(197), GFX_FX(12), GFX_FX(13), level(UI_STATUS));
}
