#include "ui/controls.h"

#include "draw.h"
#include "parts.h"

static void disc(gfx_surface_t *s, int x, int y, int r, unsigned v)
{
    gfx_circle(s, GFX_FX(x), GFX_FX(y), GFX_FX(r), level(v));
}

void home_keys(gfx_surface_t *s, const ui_controls_t *c, int cx, int cy, int gap, int r, int size)
{
    gfx_style_t text = ui_style(UI_FONT_APP, UI_FOCUS, GFX_CENTER);
    for (int i = 0; i < 2; i++) {
        int x = cx + (i ? gap : -gap);
        if (c->pressed == (i ? 1 : -1))
            disc(s, x, cy, r - 1, UI_BUTTON);
        if (c->sides[i].icon)
            gfx_icon(s, c->sides[i].icon, GFX_FX(x), GFX_FX(cy), GFX_FX(size), level(UI_FOCUS));
        else
            label(s, x, cy + 6, c->sides[i].text, 2 * gap - 2 * r, &text);
    }
    disc(s, cx, cy, r, UI_FOCUS);
    const gfx_icon_t *middle = c->playing ? &gfx_icon_pause : &gfx_icon_play;
    gfx_icon(s, middle, GFX_FX(cx + !c->playing), GFX_FX(cy), GFX_FX(size - 1),
             level(UI_BACKGROUND));
}

void home_bar(gfx_surface_t *s, int y, int width, ui_frac_t progress)
{
    if (progress < 0)
        return;
    gfx_fx_t done = (gfx_fx_t)((int64_t)GFX_FX(width) * min(progress, UI_ONE) >> 16);
    box(s, GFX_FX(12), GFX_FX(y), GFX_FX(width), GFX_FX(3), GFX_FX(1.5), UI_BAR_EMPTY);
    box(s, GFX_FX(12), GFX_FX(y), max(done, GFX_FX(3)), GFX_FX(3), GFX_FX(1.5), UI_FOCUS);
}

/* Four rows from the one above the selected, a box to tick on each. */
static void ticks(gfx_surface_t *s, const ui_controls_t *c, int width)
{
    int top = max(0, min(c->count - 4, c->selected - 1));
    for (int i = 0; i < 4 && top + i < c->count; i++) {
        const ui_tick_t *t = &c->ticks[top + i];
        bool on = top + i == c->selected;
        int y = 27 + i * 26;
        unsigned ink = on ? UI_BACKGROUND : UI_FOCUS,
                 faint = on ? UI_ON_FOCUS_SECONDARY : UI_STATUS;
        if (on)
            box(s, GFX_FX(4), GFX_FX(y - 1), GFX_FX(width + 12), GFX_FX(26), GFX_FX(9), UI_FOCUS);
        box(s, GFX_FX(12), GFX_FX(y + 5), GFX_FX(14), GFX_FX(14), GFX_FX(4), t->done ? ink : faint);
        if (t->done)
            gfx_icon(s, &gfx_icon_done, GFX_FX(19), GFX_FX(y + 12), GFX_FX(11),
                     level(on ? UI_FOCUS : 0));
        else
            box(s, GFX_FX(14), GFX_FX(y + 7), GFX_FX(10), GFX_FX(10), GFX_FX(2.6),
                on ? UI_FOCUS : 0);
        gfx_style_t name =
            ui_style(on ? UI_FONT_ROW_FOCUS : UI_FONT_ROW, t->done ? faint : ink, GFX_LEFT);
        int drawn = label(s, 33, y + 17, t->label, width - 24, &name);
        if (t->done)
            box(s, GFX_FX(33), GFX_FX(y + 11), GFX_FX(min(width - 24, drawn)), GFX_FX(1.4),
                GFX_FX(0.5), faint);
    }
}

void home_controls(gfx_surface_t *s, const ui_controls_t *c, const ui_card_t *card, int width)
{
    if (c->kind == UI_CONTROL_TICKS) {
        ticks(s, c, width);
        return;
    }
    int middle = 12 + width / 2;
    gfx_style_t title = ui_style(UI_FONT_APP, UI_FOCUS, GFX_LEFT);
    gfx_style_t line = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
    label(s, 12, 46, card->title, width, &title);
    label(s, 12, 64, card->line, width, &line);
    if (c->kind != UI_CONTROL_KEYS) {
        gfx_style_t text = ui_style(UI_FONT_ROW_FOCUS, UI_BACKGROUND, GFX_CENTER);
        box(s, GFX_FX(12), GFX_FX(80), GFX_FX(width), GFX_FX(32), GFX_FX(11), UI_FOCUS);
        label(s, middle, 101, c->button, width - 16, &text);
        return;
    }
    home_keys(s, c, middle, 91, 39, 17, 21);
    gfx_style_t caption = ui_style(UI_FONT_STATUS, UI_STATUS, GFX_CENTER);
    if (c->progress >= 0)
        home_bar(s, 120, width, c->progress);
    else
        label(s, middle, 126, c->caption, width, &caption);
}
