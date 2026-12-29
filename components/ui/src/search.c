#include "ui/search.h"

#include "draw.h"

enum { ROW_H = 28 };

static void result(gfx_surface_t *s, const ui_result_t *r, int y, bool on)
{
    unsigned ink = on ? UI_BACKGROUND : UI_FOCUS;
    unsigned secondary = on ? UI_ON_FOCUS_SECONDARY : UI_SECONDARY;
    gfx_style_t name = ui_style(on ? UI_FONT_ROW_FOCUS : UI_FONT_ROW, ink, GFX_LEFT);
    gfx_style_t kind = ui_style(UI_FONT_VALUE, secondary, GFX_RIGHT);
    if (on)
        box(s, GFX_FX(8), GFX_FX(y), GFX_FX(224), GFX_FX(ROW_H), GFX_FX(10), UI_FOCUS);
    if (r->icon)
        gfx_icon(s, r->icon, GFX_FX(25), GFX_FX(y + 14), GFX_FX(17), level(on ? ink : UI_STATUS));
    int used = label(s, 221, y + 19, r->kind, 96, &kind);
    label(s, 40, y + 19, r->label, used ? 173 - used : 181, &name);
}

void ui_search(gfx_surface_t *s, const ui_search_t *search)
{
    gfx_style_t typed = ui_style(UI_FONT_APP, UI_FOCUS, GFX_LEFT);
    gfx_style_t hint = ui_style(UI_FONT_APP, UI_HINT, GFX_LEFT);
    gfx_style_t message = ui_style(UI_FONT_VALUE, UI_SECONDARY, GFX_LEFT);
    box(s, GFX_FX(8), GFX_FX(7), GFX_FX(224), GFX_FX(32), GFX_FX(11), UI_CARD);
    gfx_icon(s, &gfx_icon_search, GFX_FX(24), GFX_FX(23), GFX_FX(15), level(UI_SECONDARY));
    int x = 38 + label(s, 38, 29, search->typed, 184, &typed);
    label(s, x + 3, 29, search->completion, 218 - x, &hint);
    box(s, GFX_FX(x + 1), GFX_FX(15), GFX_FX(2), GFX_FX(17), 0, UI_FOCUS);

    int y = 47;
    if (search->message) {
        label(s, 12, 62, search->message, 216, &message);
        y = 70;
    }
    for (int i = 0; i < search->count && y + ROW_H <= GFX_H; i++, y += ROW_H)
        result(s, &search->results[i], y, i == search->selected);
}
