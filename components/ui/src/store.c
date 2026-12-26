#include "ui/store.h"

#include <stdio.h>

#include "draw.h"
#include "gfx/color.h"
#include "tiles.h"

enum { TOP = 27, PITCH = 36, BUTTON_Y = 105 };

static int text(gfx_surface_t *s, int x, int y, const char *t, int width, const gfx_font_t *font,
                unsigned v, gfx_align_t align)
{
    gfx_style_t style = ui_style(font, v, align);
    return label(s, x, y, t, width, &style);
}

/* Artwork is part of the listing. Packages without a picture use the supplied vector icon. */
static void tile(gfx_surface_t *s, gfx_scene_t *scene, const char *id, const gfx_icon_t *icon,
                 int x, int y, int size, bool on)
{
    const gfx_sprite_image_t *image = ui_tile_art(id);
    if (image && scene && scene->sprite_count < GFX_SPRITES) {
        gfx_rect(s, x - size / 2, y - size / 2, size, size, level(0));
        scene->sprites[scene->sprite_count++] =
            (gfx_sprite_t){image, x - size / 2, y - size / 2,
                           gfx_grey(on ? UI_FOCUS : UI_BACKGROUND), size};
        return;
    }
    box(s, GFX_FX(x - size / 2), GFX_FX(y - size / 2), GFX_FX(size), GFX_FX(size),
        GFX_FX(size) / 4, on ? UI_BACKGROUND : UI_CARD);
    gfx_icon(s, icon ? icon : &gfx_icon_store, GFX_FX(x), GFX_FX(y), GFX_FX(size) * 3 / 5,
             level(UI_FOCUS));
}

static void row(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_row_t *r, int cy, bool on)
{
    if (on)
        box(s, GFX_FX(4), GFX_FX(cy - 17), GFX_FX(228), GFX_FX(34), GFX_FX(10), UI_FOCUS);
    tile(s, scene, r->id, r->icon, 24, cy, on ? 28 : 26, on);
    unsigned ink = on ? UI_BACKGROUND : UI_FOCUS;
    unsigned quiet = on ? UI_ON_FOCUS_SECONDARY : UI_STATUS;
    int right = 222;
    if (r->mark) {
        gfx_icon(s, r->mark, GFX_FX(right - 7), GFX_FX(cy), GFX_FX(14), level(on ? ink : quiet));
        right -= 19;
    }
    const gfx_font_t *font = on ? UI_FONT_ROW_FOCUS : UI_FONT_ROW;
    int space = right - 45, w = gfx_text_width(font, r->name, strlen(r->name), 0);
    if (w > space)
        font = on ? UI_FONT_VALUE_STRONG : UI_FONT_VALUE;
    /* Keep a long name whole in preference to repeating the size on the detail page. */
    if (r->value && w + 6 + gfx_text_width(UI_FONT_STATUS, r->value, strlen(r->value), 0) <= space)
        text(s, right, cy + 4, r->value, space - w - 6, UI_FONT_STATUS, quiet, GFX_RIGHT);
    text(s, 45, cy + 5, r->name, space, font, ink, GFX_LEFT);
}

/* Indicate the available page keys around the page number. */
static void chevron(gfx_surface_t *s, int tip, int step)
{
    for (int i = 0; i <= 3; ++i) {
        gfx_rect(s, tip + step * i, 13 - i, 2, 1, level(UI_STATUS));
        if (i)
            gfx_rect(s, tip + step * i, 13 + i, 2, 1, level(UI_STATUS));
    }
}

void ui_store_list(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_list_t *l)
{
    ui_status(s, &l->status);
    int x = 12;
    if (l->title) {
        bool wide = gfx_text_width(UI_FONT_TITLE, l->title, strlen(l->title), 0) > 68;
        x += text(s, x, 20, l->title, 90, wide ? UI_FONT_ROW_FOCUS : UI_FONT_TITLE, UI_FOCUS, GFX_LEFT)
             + (wide ? 8 : 12);
    }
    int right = l->next ? 174 : 182;
    int w = text(s, right, 18, l->position, 55, UI_FONT_STATUS, UI_STATUS, GFX_RIGHT);
    if (l->next)
        chevron(s, 181, -1);
    if (l->previous)
        chevron(s, right - w - 9, 1);
    unsigned ink = l->title ? UI_SECONDARY : UI_FOCUS;
    gfx_icon(s, &gfx_icon_search, GFX_FX(x + 6), GFX_FX(13), GFX_FX(13), level(ink));
    int width = right - w - x - 21 - (l->previous ? 9 : 0);
    const char *query = l->search;
    if (!l->title) {
        const char *end = query + strlen(query);
        while (query < end && gfx_text_width(UI_FONT_ROW_FOCUS, query, end - query, 0) > width - 5)
            gfx_utf8(&query, end);
    }
    int used = text(s, x + 17, 18, query, width, l->title ? UI_FONT_STATUS : UI_FONT_ROW_FOCUS,
                    ink, GFX_LEFT);
    if (!l->title)
        gfx_rect(s, x + 19 + used, 6, 2, 15, level(UI_FOCUS));
    if (!l->total) {
        text(s, 120, 80, l->empty, 220, UI_FONT_ROW, UI_STATUS, GFX_CENTER);
        return;
    }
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
    if (l->total > UI_STORE_ROWS) {
        int track = GFX_H - TOP - 6, h = max(8, track * UI_STORE_ROWS / l->total);
        int y = (track - h) * (l->first * PITCH + shift) / ((l->total - UI_STORE_ROWS) * PITCH);
        box(s, GFX_FX(235), GFX_FX(TOP + 3 + y), GFX_FX(2), GFX_FX(h), GFX_FX(1), UI_SECONDARY);
    }
}

static void head(gfx_surface_t *s, gfx_scene_t *scene, const ui_status_t *status, const char *id,
                 const gfx_icon_t *icon, const char *name, const char *line)
{
    ui_status(s, status);
    tile(s, scene, id, icon, 31, 44, 42, false);
    const gfx_font_t *font = gfx_text_width(UI_FONT_TITLE, name, strlen(name), 0) <= 170
                                 ? UI_FONT_TITLE
                                 : UI_FONT_ROW_FOCUS;
    text(s, 60, 41, name, 170, font, UI_FOCUS, GFX_LEFT);
    text(s, 60, 59, line, 170, UI_FONT_VALUE, UI_STATUS, GFX_LEFT);
}

/* Break descriptions and warnings at a word boundary. */
static void summary(gfx_surface_t *s, const char *t, bool notice)
{
    const gfx_font_t *font = notice ? UI_FONT_VALUE_STRONG : UI_FONT_VALUE;
    gfx_style_t style = ui_style(font, notice ? UI_FOCUS : UI_ROW_ICON, GFX_LEFT);
    size_t n = strlen(t), fit = gfx_text_fit(font, t, n, 0, 216);
    int y = 89;
    if (fit < n) {
        size_t k = fit;
        while (k && t[k] != ' ')
            k--;
        fit = k ? k : fit;
        gfx_text(s, 12, 81, t, fit, &style);
        while (fit < n && t[fit] == ' ')
            fit++;
        t += fit;
        n -= fit;
        y = 98;
    }
    gfx_text_ellipsis(s, 12, y, t, n, 216, &style);
}

static void buttons(gfx_surface_t *s, const char *first, const char *second, int selected)
{
    for (int i = 0; i < (second ? 2 : 1); i++) {
        int x = 6 + 116 * i, width = second ? 112 : 228;
        bool on = i == selected;
        box(s, GFX_FX(x), GFX_FX(BUTTON_Y + !on), GFX_FX(width), GFX_FX(on ? 28 : 26),
            GFX_FX(10), on ? UI_FOCUS : UI_CARD);
        text(s, x + width / 2, BUTTON_Y + 19, i ? second : first, width - 12,
             on ? UI_FONT_ROW_FOCUS : UI_FONT_ROW, on ? UI_BACKGROUND : UI_FOCUS, GFX_CENTER);
    }
}

void ui_store_app(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_app_t *a)
{
    head(s, scene, &a->status, a->id, a->icon, a->name, a->line);
    if (a->note || a->summary)
        summary(s, a->note ? a->note : a->summary, a->note != NULL);
    text(s, 12, 89, a->hint, 216, UI_FONT_VALUE, UI_SECONDARY, GFX_LEFT);
    buttons(s, a->buttons[0], a->buttons[1], a->selected);
}

void ui_store_progress(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_progress_t *p)
{
    int v = max(0, min(p->percent, 100));
    char value[8];
    snprintf(value, sizeof value, "%d%%", v);
    head(s, scene, &p->status, p->id, p->icon, p->name, p->line);
    int w = text(s, 228, 87, value, 50, UI_FONT_VALUE_STRONG, UI_FOCUS, GFX_RIGHT);
    text(s, 12, 87, p->what, 210 - w, UI_FONT_STATUS, UI_ROW_ICON, GFX_LEFT);
    box(s, GFX_FX(12), GFX_FX(95), GFX_FX(216), GFX_FX(7), GFX_FX(4), UI_SHEET);
    if (v)
        box(s, GFX_FX(12), GFX_FX(95), GFX_FX(216) * v / 100, GFX_FX(7), GFX_FX(4), UI_FOCUS);
    text(s, 120, 123, p->esc, 216, UI_FONT_STATUS, UI_SECONDARY, GFX_CENTER);
}

void ui_store_note(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_note_t *n)
{
    ui_status(s, &n->status);
    text(s, 12, 20, n->title, 170, UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    if (n->icon)
        gfx_icon(s, n->icon, GFX_FX(120), GFX_FX(49), GFX_FX(33), level(UI_FOCUS));
    else
        tile(s, scene, "@store", &gfx_icon_store, 120, 51, 42, false);
    text(s, 120, 91, n->line, 224, UI_FONT_ROW_FOCUS, UI_FOCUS, GFX_CENTER);
    if (n->action)
        buttons(s, n->action, NULL, 0);
}
