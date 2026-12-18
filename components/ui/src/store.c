#include "ui/store.h"

#include "draw.h"

enum { TILE = 36, BUTTON_Y = 106, LINE = 17 };

static void text(gfx_surface_t *s, int x, int y, const char *t, const gfx_font_t *font, unsigned v)
{
    gfx_style_t style = ui_style(font, v, GFX_LEFT);
    label(s, x, y, t, 228 - x, &style);
}

/* The tile with the icon, the name and the line beside it. */
static void head(gfx_surface_t *s, const ui_status_t *status, const gfx_icon_t *icon,
                 const char *name, const char *line)
{
    ui_status(s, status);
    box(s, GFX_FX(12), GFX_FX(25), GFX_FX(TILE), GFX_FX(TILE), GFX_FX(TILE) * 6 / 25, UI_CARD);
    if (icon)
        gfx_icon(s, icon, GFX_FX(12 + TILE / 2), GFX_FX(25 + TILE / 2), GFX_FX(TILE) * 29 / 50,
                 level(UI_STATUS));
    text(s, 58, 41, name, UI_FONT_TITLE, UI_FOCUS);
    text(s, 58, 59, line, UI_FONT_VALUE, UI_SECONDARY);
}

/* Two lines, broken after the last space that fits. The second ends with an ellipsis when the
 * text goes on. */
static void summary(gfx_surface_t *s, const char *t)
{
    gfx_style_t style = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
    size_t n = strlen(t), fit = gfx_text_fit(UI_FONT_VALUE, t, n, 0, 216);
    int y = 80;
    if (fit < n) {
        size_t k = fit;
        while (k && t[k] != ' ')
            k--;
        fit = k ? k : fit;
        gfx_text(s, 12, y, t, fit, &style);
        while (fit < n && t[fit] == ' ')
            fit++;
        t += fit;
        n -= fit;
        y += LINE;
    }
    gfx_text_ellipsis(s, 12, y, t, n, 216, &style);
}

static void buttons(gfx_surface_t *s, const char *const b[2], int selected)
{
    if (!b[1]) {
        gfx_style_t style = ui_style(UI_FONT_ROW_FOCUS, UI_BACKGROUND, GFX_CENTER);
        box(s, GFX_FX(8), GFX_FX(BUTTON_Y), GFX_FX(224), GFX_FX(27), GFX_FX(10), UI_FOCUS);
        label(s, 120, BUTTON_Y + 18, b[0], 216, &style);
        return;
    }
    /* The selected one is white and larger, more so towards the edge of the screen. */
    for (int i = 0; i < 2; i++) {
        bool on = i == selected;
        int x = 8 + 116 * i;
        gfx_style_t style = ui_style(on ? UI_FONT_ROW_FOCUS : UI_FONT_ROW,
                                     on ? UI_BACKGROUND : UI_FOCUS, GFX_CENTER);
        if (on)
            box(s, GFX_FX(x - (i ? 2 : 4)), GFX_FX(BUTTON_Y - 1), GFX_FX(114), GFX_FX(29),
                GFX_FX(11), UI_FOCUS);
        else
            box(s, GFX_FX(x), GFX_FX(BUTTON_Y), GFX_FX(108), GFX_FX(27), GFX_FX(10), UI_CARD);
        label(s, x + 54, BUTTON_Y + 18, b[i], 100, &style);
    }
}

void ui_store_app(gfx_surface_t *s, const ui_store_app_t *a)
{
    head(s, &a->status, a->icon, a->name, a->line);
    if (a->summary)
        summary(s, a->summary);
    text(s, 12, 84, a->note, UI_FONT_VALUE_STRONG, UI_FOCUS);
    text(s, 12, 86, a->hint, UI_FONT_VALUE, UI_SECONDARY);
    buttons(s, a->buttons, a->selected);
}

void ui_store_progress(gfx_surface_t *s, const ui_store_progress_t *p)
{
    int w = 216, v = max(0, min(p->percent, 100));
    head(s, &p->status, p->icon, p->name, p->line);
    text(s, 12, 88, p->what, UI_FONT_VALUE, UI_STATUS);
    box(s, GFX_FX(12), GFX_FX(97), GFX_FX(w), GFX_FX(4), GFX_FX(2), UI_CARD);
    if (v)
        box(s, GFX_FX(12), GFX_FX(97), GFX_FX(w) * v / 100, GFX_FX(4), GFX_FX(2), UI_FOCUS);
    text(s, 12, 122, p->esc, UI_FONT_VALUE, UI_SECONDARY);
}

void ui_store_note(gfx_surface_t *s, const ui_store_note_t *n)
{
    if (n->empty) {
        ui_list(s, &(ui_list_t){n->status, n->title, NULL, 0, 0, 0});
        text(s, 18, 47, n->line, UI_FONT_ROW, UI_SECONDARY);
        return;
    }
    if (!n->row) {
        ui_status(s, &n->status);
        text(s, 12, 22, n->title, UI_FONT_TITLE, UI_FOCUS);
        text(s, 12, 50, n->line, UI_FONT_VALUE, UI_STATUS);
        return;
    }
    ui_list(s, &(ui_list_t){n->status, n->title, n->row, 1, 0, -2 * UI_ONE});
    text(s, 12, 50, n->line, UI_FONT_VALUE_STRONG, UI_FOCUS);
}
