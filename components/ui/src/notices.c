#include "ui/notices.h"

#include "draw.h"
#include "tiles.h"

enum { TOP = 27, PITCH = 36, TILE_X = 24, TEXT_X = 45, RIGHT = 222 };

static void heading(gfx_surface_t *s, const ui_status_t *status, const char *title)
{
    gfx_style_t style = ui_style(UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    label(s, 12, 20, title, ui_status_room(status), &style);
    ui_status(s, status);
}

static void row(gfx_surface_t *s, gfx_scene_t *scene, const ui_notice_t *n, int cy, bool on)
{
    unsigned ink = on ? UI_BACKGROUND : UI_FOCUS;
    unsigned quiet = on ? UI_ON_FOCUS_SECONDARY : UI_STATUS;
    if (on)
        box(s, GFX_FX(4), GFX_FX(cy - 17), GFX_FX(228), GFX_FX(34), GFX_FX(10), UI_FOCUS);
    gfx_style_t title = ui_style(n->fresh ? UI_FONT_VALUE_STRONG : UI_FONT_VALUE, ink, GFX_LEFT);
    if (n->action) {
        label(s, TEXT_X, cy + 5, n->title, RIGHT - TEXT_X, &title);
        return;
    }
    ui_app_tile(s, scene, n->id, n->icon, TILE_X, cy, on ? 28 : 26, on ? UI_FOCUS : UI_BACKGROUND);
    /* A title alone sits in the middle. Its time stays on the same line. */
    int y = n->line ? cy - 2 : cy + 5;
    gfx_style_t small = ui_style(UI_FONT_STATUS, quiet, GFX_RIGHT);
    int used = label(s, RIGHT, y, n->when, 90, &small);
    label(s, TEXT_X, y, n->title, RIGHT - TEXT_X - (used ? used + 8 : 0), &title);
    small.align = GFX_LEFT;
    label(s, TEXT_X, cy + 13, n->line, RIGHT - TEXT_X, &small);
}

void ui_notices(gfx_surface_t *s, gfx_scene_t *scene, const ui_notices_t *l)
{
    heading(s, &l->status, l->title);
    gfx_rect_t clip = s->clip;
    scene->sprite_top = TOP;
    gfx_surface_clip(s, &(gfx_rect_t){0, TOP, GFX_W, GFX_H - TOP});
    int shift = (l->scroll * PITCH + UI_ONE / 2) >> 16;
    for (int i = 0; i < l->count; i++) {
        int cy = TOP + PITCH / 2 + i * PITCH - shift;
        if (cy + 17 > TOP && cy - 17 < GFX_H)
            row(s, scene, &l->rows[i], cy, l->first + i == l->selected);
    }
    s->clip = clip;
    if (l->total > UI_NOTICES_ROWS) {
        int track = GFX_H - TOP - 6, h = max(8, track * UI_NOTICES_ROWS / l->total);
        int y = (track - h) * (l->first * PITCH + shift) / ((l->total - UI_NOTICES_ROWS) * PITCH);
        box(s, GFX_FX(235), GFX_FX(TOP + 3 + y), GFX_FX(2), GFX_FX(h), GFX_FX(1), UI_SECONDARY);
    }
}

void ui_notices_empty(gfx_surface_t *s, const ui_status_t *status, const char *title,
                      const char *says, const char *line)
{
    heading(s, status, title);
    gfx_style_t first = ui_style(UI_FONT_APP, UI_FOCUS, GFX_CENTER);
    gfx_style_t second = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_CENTER);
    gfx_icon(s, &gfx_icon_bell, GFX_FX(120), GFX_FX(54), GFX_FX(33), level(UI_FOCUS));
    label(s, 120, 95, says, 224, &first);
    label(s, 120, 114, line, 224, &second);
}
