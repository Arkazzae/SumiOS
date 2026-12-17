#include "ui/list.h"

#include "draw.h"

enum { TOP = 30, PITCH = 26, SWITCH_W = 24, SWITCH_H = 14 };

/* Not in the design pictures. The track takes the row's text colour when on, and only the
 * selected row has anything white. */
static void toggle(gfx_surface_t *s, int right, int y, bool on, bool selected)
{
    static const uint8_t track[2][2] = {{UI_BUTTON, UI_STATUS}, {UI_STATUS, UI_BACKGROUND}};
    int x = right - SWITCH_W;
    box(s, GFX_FX(x), GFX_FX(y + 5), GFX_FX(SWITCH_W), GFX_FX(SWITCH_H), GFX_FX(7),
        track[selected][on]);
    box(s, GFX_FX(x + (on ? 12 : 2)), GFX_FX(y + 7), GFX_FX(10), GFX_FX(10), GFX_FX(5),
        selected ? UI_FOCUS : UI_CARD);
}

static void row(gfx_surface_t *s, const ui_row_t *r, int y, bool on)
{
    int x = on ? 4 : 8, w = on ? 232 : 224, right = x + w - 11;
    unsigned ink = on ? UI_BACKGROUND : UI_FOCUS;
    unsigned secondary = on ? UI_ON_FOCUS_SECONDARY : UI_SECONDARY;
    gfx_style_t name = ui_style(on ? UI_FONT_ROW_FOCUS : UI_FONT_ROW, ink, GFX_LEFT);
    gfx_style_t value = ui_style(UI_FONT_VALUE, secondary, GFX_RIGHT);
    box(s, GFX_FX(x), GFX_FX(on ? y - 1 : y), GFX_FX(w), GFX_FX(on ? 26 : 24), GFX_FX(9),
        on ? UI_FOCUS : UI_CARD);
    if (r->icon)
        gfx_icon(s, r->icon, GFX_FX(23), GFX_FX(y + 12), GFX_FX(15), level(on ? ink : UI_ROW_ICON));
    int used;
    if (r->toggle != UI_NO_SWITCH) {
        toggle(s, right, y, r->toggle == UI_SWITCH_ON, on);
        used = SWITCH_W;
    } else {
        used = label(s, right, y + 17, r->value, 96, &value);
    }
    label(s, 38, y + 17, r->label, right - 46 - used, &name);
}

void ui_list(gfx_surface_t *s, const ui_list_t *list)
{
    gfx_style_t title = ui_style(UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    label(s, 12, 22, list->title, 180, &title);
    ui_status(s, &list->status);

    /* Rows move by whole pixels so that their text stays on the same pixels as their shape. */
    gfx_rect_t clip = s->clip;
    int y0 = max(clip.y, TOP - 2);
    int16_t h = (int16_t)(clip.y + clip.h - y0);
    gfx_surface_clip(s, &(gfx_rect_t){clip.x, (int16_t)y0, clip.w, h});
    int64_t top = (int64_t)TOP * UI_ONE - (int64_t)list->scroll * PITCH;
    for (int i = 0; i < list->count; i++) {
        /* Rounded down: the shift is arithmetic on every compiler this builds with. */
        int y = (int)((top + (int64_t)i * PITCH * UI_ONE + UI_ONE / 2) >> 16);
        if (y > -PITCH && y < GFX_H)
            row(s, &list->rows[i], y, i == list->selected);
    }
    s->clip = clip;
}
