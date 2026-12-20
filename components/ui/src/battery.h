#pragma once
#include "draw.h"

/* Shared with the standalone launcher, which has its own status text. */
static inline void ui_battery(gfx_surface_t *s, unsigned percent, unsigned ink,
                              unsigned outline, unsigned background)
{
    gfx_fx_t fill = GFX_FX(13) * (gfx_fx_t)min((int)percent, 100) / 100;
    box(s, GFX_FX(209), GFX_FX(8), GFX_FX(17), GFX_FX(9), GFX_FX(3), outline);
    box(s, GFX_FX(210), GFX_FX(9), GFX_FX(15), GFX_FX(7), GFX_FX(2.2), background);
    box(s, GFX_FX(211), GFX_FX(10), max(fill, GFX_FX(2)), GFX_FX(5), GFX_FX(1.4), ink);
    box(s, GFX_FX(227), GFX_FX(11), GFX_FX(1.6), GFX_FX(3), GFX_FX(0.6), outline);
}
