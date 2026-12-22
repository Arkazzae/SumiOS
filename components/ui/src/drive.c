#include "ui/drive.h"

#include "draw.h"

enum { HALF = GFX_W / 2, HALF_H = 78 };
enum { CARD_W = 34, CARD_H = 46, CARD_X = (HALF - CARD_W) / 2, CARD_Y = 26 };

/* The outline of the card, `in` px smaller on every side. */
static void card(gfx_surface_t *s, int x, int in, unsigned v)
{
    int l = x + in, t = CARD_Y + in, r = x + CARD_W - in, b = CARD_Y + CARD_H - in;
    /* The slanted corner is 9 px wide and 10 px high, and moves in as far as the sides. */
    gfx_fx_t cut = GFX_FX(in) * 2 / 5;
    const gfx_point_t p[] = {
        {GFX_FX(l), GFX_FX(t)},
        {GFX_FX(x + CARD_W - 9) - cut, GFX_FX(t)},
        {GFX_FX(r), GFX_FX(CARD_Y + 10) + cut},
        {GFX_FX(r), GFX_FX(b)},
        {GFX_FX(l), GFX_FX(b)},
    };
    gfx_polygon(s, p, sizeof p / sizeof *p, level(v));
}

static void names(gfx_surface_t *s, const ui_drive_t *d, unsigned v)
{
    gfx_style_t name = ui_style(UI_FONT_VALUE_STRONG, v, GFX_CENTER);
    for (int i = 0; i < 2; i++)
        label(s, HALF / 2 + i * HALF, 17, d->names[i], HALF - 8, &name);
}

void ui_drive(gfx_surface_t *s, const ui_drive_t *d)
{
    /* Both halves without the card, then the white one with it over them. */
    gfx_rect(s, 0, 0, GFX_W, HALF_H, level(UI_CARD));
    names(s, d, UI_SECONDARY);
    for (int i = 0; i < 2; i++) {
        card(s, i * HALF + CARD_X, 0, UI_OUTLINE);
        card(s, i * HALF + CARD_X, 1, UI_CARD);
    }
    int x = (int)(((int64_t)d->side * HALF + UI_ONE / 2) >> 16);
    gfx_rect(s, x, 0, HALF, HALF_H, level(UI_FOCUS));
    gfx_rect_t clip = s->clip;
    gfx_surface_clip(s, &(gfx_rect_t){(int16_t)x, 0, HALF, HALF_H});
    names(s, d, UI_BACKGROUND);
    s->clip = clip;
    x += CARD_X;
    card(s, x, 0, UI_BACKGROUND);
    for (int i = 0; i < 4; i++)
        gfx_rect(s, x + 5 + i * 5, CARD_Y + 4, 3, 8, level(UI_FOCUS));
    box(s, GFX_FX(x + 4), GFX_FX(CARD_Y + 18), GFX_FX(CARD_W - 8), GFX_FX(23), GFX_FX(3), UI_FOCUS);

    gfx_style_t title = ui_style(UI_FONT_APP, UI_FOCUS, GFX_CENTER);
    gfx_style_t line = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_CENTER);
    bool two = d->lines[1];
    label(s, 120, two ? 97 : 104, d->title, 232, &title);
    label(s, 120, two ? 114 : 124, d->lines[0], 232, &line);
    label(s, 120, 130, d->lines[1], 232, &line);
}
