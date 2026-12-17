#include "ui/strip.h"

#include "draw.h"
#include "parts.h"

enum { MARKED = 32 }; /* How much a marked picture dims, in 1/64. */

/* The top of the sheet, from 48 px above the screen to 6 px below its edge, slowing down. */
static int top(const ui_strip_t *strip)
{
    int64_t rest = UI_ONE - max(0, min(strip->shown, UI_ONE));
    return 6 - (int)((54 * rest * rest / UI_ONE * rest / UI_ONE + UI_ONE / 2) / UI_ONE);
}

void ui_strip(gfx_surface_t *s, const ui_strip_t *strip)
{
    const ui_controls_t *c = strip->controls;
    int y = top(strip);
    ui_control_t kind = c ? c->kind : UI_CONTROL_TICKS;
    box(s, GFX_FX(8), GFX_FX(y), GFX_FX(224), GFX_FX(46), GFX_FX(14), UI_SHEET);
    box(s, GFX_FX(14), GFX_FX(y + 6), GFX_FX(34), GFX_FX(34), GFX_FX(8), UI_BACKGROUND);
    int width = kind == UI_CONTROL_STOP || kind == UI_CONTROL_TICKS ? 128
                : kind == UI_CONTROL_BUTTON                         ? 92
                                                                    : 98;
    gfx_style_t title = ui_style(UI_FONT_ROW_FOCUS, UI_FOCUS, GFX_LEFT);
    gfx_style_t line = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
    label(s, 56, y + 19, strip->title, width, &title);
    label(s, 56, y + 36, strip->line, width, &line);
    if (kind == UI_CONTROL_STOP) {
        gfx_circle(s, GFX_FX(206), GFX_FX(y + 23), GFX_FX(14), level(UI_FOCUS));
        box(s, GFX_FX(201), GFX_FX(y + 18), GFX_FX(10), GFX_FX(10), GFX_FX(2.4), UI_BACKGROUND);
    } else if (kind == UI_CONTROL_BUTTON) {
        gfx_style_t text = ui_style(UI_FONT_VALUE_STRONG, UI_BACKGROUND, GFX_CENTER);
        box(s, GFX_FX(154), GFX_FX(y + 9), GFX_FX(68), GFX_FX(28), GFX_FX(10), UI_FOCUS);
        label(s, 188, y + 28, c->button, 60, &text);
    } else if (kind == UI_CONTROL_KEYS) {
        bool icons = c->sides[0].icon;
        home_keys(s, c, icons ? 191 : 188, y + 23, icons ? 25 : 28, 13, 15);
    }
}

void ui_strip_scene(const ui_strip_t *strip, gfx_round_t *sheet, gfx_picture_t *picture,
                    gfx_scene_t *scene)
{
    int y = top(strip);
    *sheet = (gfx_round_t){GFX_FX(8), GFX_FX(y), GFX_FX(224), GFX_FX(46), GFX_FX(14)};
    *picture = (gfx_picture_t){strip->picture, 14, (int16_t)(y + 6), GFX_FX(8),
                               strip->marked ? MARKED : 0};
    scene->sheet = sheet;
    scene->above = picture;
}
