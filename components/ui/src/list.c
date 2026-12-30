#include "ui/list.h"

#include "draw.h"

enum {
    TOP = 30,
    HELLO_TOP = 82,
    PITCH = 26,
    VALUE_W = 100, /* At most, so that "999 MB wolne" fits. */
    SWITCH_W = 24,
    SWITCH_H = 14,
    NETWORK_W = 45,
};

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

/* The bars of the signal over the missing ones, and a lock left of them. */
static void network(gfx_surface_t *s, const ui_row_t *r, int right, int y, bool on)
{
    static const gfx_icon_t *const bars[3] = {&gfx_icon_wifi_1, &gfx_icon_wifi_2, &gfx_icon_wifi};
    gfx_fx_t cy = GFX_FX(y + 12);
    if (r->bars < 3)
        gfx_icon(s, &gfx_icon_wifi, GFX_FX(right - 7), cy, GFX_FX(15),
                 level(on ? UI_ROW_ICON : UI_BUTTON));
    gfx_icon(s, bars[min(r->bars, 3) - 1], GFX_FX(right - 7), cy, GFX_FX(15),
             level(on ? UI_BACKGROUND : UI_ROW_ICON));
    if (r->locked)
        gfx_icon(s, &gfx_icon_lock, GFX_FX(right - 27), cy, GFX_FX(13),
                 level(on ? UI_ON_FOCUS_SECONDARY : UI_SECONDARY));
}

static void row(gfx_surface_t *s, const ui_row_t *r, int x_text, int y, bool on)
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
    if (r->bars) {
        network(s, r, right, y, on);
        used = NETWORK_W;
    } else if (r->toggle != UI_NO_SWITCH) {
        toggle(s, right, y, r->toggle == UI_SWITCH_ON, on);
        used = SWITCH_W;
    } else {
        /* A short name leaves its room to a long value. */
        int left = right - x_text - 8 - gfx_text_width(name.font, r->label, strlen(r->label), name.track);
        used = label(s, right, y + 17, r->value, max(VALUE_W, left), &value);
    }
    label(s, x_text, y + 17, r->label, right - x_text - 8 - used, &name);
}

/* Rows from `top` down, clipped there so that they scroll under what is above. */
static void rows(gfx_surface_t *s, const ui_list_t *list, int top)
{
    int x_text = 18;
    for (int i = 0; i < list->count; i++)
        if (list->rows[i].icon)
            x_text = 38;

    /* Rows move by whole pixels so that their text stays on the same pixels as their shape. */
    gfx_rect_t clip = s->clip;
    int y0 = max(clip.y, top - 2);
    int16_t h = (int16_t)(clip.y + clip.h - y0);
    gfx_surface_clip(s, &(gfx_rect_t){clip.x, (int16_t)y0, clip.w, h});
    int64_t first = (int64_t)top * UI_ONE - (int64_t)list->scroll * PITCH;
    for (int i = 0; i < list->count; i++) {
        /* Rounded down: the shift is arithmetic on every compiler this builds with. */
        int y = (int)((first + (int64_t)i * PITCH * UI_ONE + UI_ONE / 2) >> 16);
        if (y > -PITCH && y < GFX_H)
            row(s, &list->rows[i], x_text, y, i == list->selected);
    }
    s->clip = clip;
}

void ui_list(gfx_surface_t *s, const ui_list_t *list)
{
    gfx_style_t title = ui_style(UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    label(s, 12, 22, list->title, ui_status_room(&list->status) + 8, &title);
    ui_status(s, &list->status);
    rows(s, list, TOP);
}

void ui_hello(gfx_surface_t *s, const ui_list_t *list)
{
    gfx_style_t word = ui_style(UI_FONT_HELLO, UI_FOCUS, GFX_LEFT);
    label(s, 10, 66, list->title, 220, &word);
    ui_status(s, &list->status);
    rows(s, list, HELLO_TOP);
}
