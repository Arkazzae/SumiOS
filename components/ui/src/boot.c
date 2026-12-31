#include "ui/boot.h"

#include "draw.h"
#include "wordmark.h"

void wordmark(gfx_surface_t *s)
{
    for (int i = 0; i < UI_WORDMARK_LETTERS; i++) {
        const ui_letter_t *l = &ui_wordmark[i];
        gfx_icon(s, &l->outline, GFX_FX(120) + l->x, ui_wordmark_y, ui_wordmark_size,
                 level(UI_FOCUS));
    }
}

void ui_boot_bar(gfx_surface_t *s, int y, ui_frac_t progress)
{
    int64_t done = (int64_t)GFX_FX(129) * min(max(progress, 0), UI_ONE) >> 16;
    box(s, GFX_FX(55.5), GFX_FX(y), GFX_FX(129), GFX_FX(UI_BOOT_ROWS), GFX_FX(2), UI_SHEET);
    box(s, GFX_FX(55.5), GFX_FX(y), (gfx_fx_t)done, GFX_FX(UI_BOOT_ROWS), GFX_FX(2), UI_FOCUS);
}

void ui_boot(gfx_surface_t *s, ui_frac_t progress)
{
    wordmark(s);
    ui_boot_bar(s, UI_BOOT_Y, progress);
}
