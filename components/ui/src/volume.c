#include "ui/volume.h"

#include "draw.h"

gfx_round_t ui_volume_sheet(void)
{
    return (gfx_round_t){GFX_FX(20), GFX_FX(3), GFX_FX(200), GFX_FX(22), GFX_FX(9)};
}

void ui_volume(gfx_surface_t *s, unsigned percent)
{
    unsigned p = percent > 100 ? 100 : percent;
    char number[4] = {(char)('0' + p / 100), (char)('0' + p / 10 % 10), (char)('0' + p % 10), 0};
    gfx_style_t text = ui_style(UI_FONT_VALUE_STRONG, UI_FOCUS, GFX_RIGHT);
    gfx_round_t sheet = ui_volume_sheet();
    gfx_round(s, &sheet, level(UI_SHEET));
    gfx_icon(s, p ? &gfx_icon_sound : &gfx_icon_mute, GFX_FX(34), GFX_FX(14), GFX_FX(15),
             level(UI_FOCUS));
    box(s, GFX_FX(48), GFX_FX(11), GFX_FX(134), GFX_FX(6), GFX_FX(3), UI_OUTLINE);
    if (p)
        box(s, GFX_FX(48), GFX_FX(11), max(GFX_FX(6), GFX_FX(134) * (gfx_fx_t)p / 100), GFX_FX(6),
            GFX_FX(3), UI_FOCUS);
    label(s, 211, 19, number + (p < 100) + (p < 10), 40, &text);
}
