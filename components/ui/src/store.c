#include "ui/store.h"

#include <stdio.h>

#include "draw.h"
#include "gfx/color.h"
#include "tiles.h"

enum { TOP = 27, PITCH = 36, BUTTON_Y = 105 };

/* The shelf is a grid of five columns. The featured part above is drawn shorter so the
 * bright row and, cut off at the bottom, the dimmed next row both fit beneath it. */
enum {
    GRID_COL0 = 24,  /* Centre of the first column; the first tile keeps this margin. */
    GRID_STEP = 48,  /* Between column centres. */
    SHELF_Y = 102,   /* Centre of the bright row. */
    SHELF_PEEK_Y = 126, /* Centre of the dimmed next row, which the bottom edge cuts off. */
    SHELF_MORE_Y = 131, /* Baseline of the "N more apps" line, clear below the last tile. */
    SHELF_BAND = 86, /* Top of the dark band behind the grid. */
};

static int text(gfx_surface_t *s, int x, int y, const char *t, int width, const gfx_font_t *font,
                unsigned v, gfx_align_t align)
{
    gfx_style_t style = ui_style(font, v, align);
    return label(s, x, y, t, width, &style);
}

/* What the top line moves to the left for the bell. */
static int aside(const ui_status_t *status)
{
    return 172 - ui_status_room(status);
}

void ui_app_tile(gfx_surface_t *s, gfx_scene_t *scene, const char *id, const gfx_icon_t *icon, int x,
                 int y, int size, unsigned background)
{
    const gfx_sprite_image_t *image = ui_tile_art(id);
    if (image && scene && scene->sprite_count < GFX_SPRITES) {
        gfx_rect(s, x - size / 2, y - size / 2, size, size, level(0));
        scene->sprites[scene->sprite_count++] =
            (gfx_sprite_t){image, x - size / 2, y - size / 2,
                           gfx_grey(background), size};
        return;
    }
    box(s, GFX_FX(x - size / 2), GFX_FX(y - size / 2), GFX_FX(size), GFX_FX(size),
        GFX_FX(size) / 4, background ? UI_BACKGROUND : UI_CARD);
    gfx_icon(s, icon ? icon : &gfx_icon_store, GFX_FX(x), GFX_FX(y), GFX_FX(size) * 3 / 5,
             level(UI_FOCUS));
}

static void row(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_row_t *r, int cy, bool on)
{
    if (on)
        box(s, GFX_FX(4), GFX_FX(cy - 17), GFX_FX(228), GFX_FX(34), GFX_FX(10), UI_FOCUS);
    ui_app_tile(s, scene, r->id, r->icon, 24, cy, on ? 28 : 26, on ? UI_FOCUS : UI_BACKGROUND);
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

/* The selected app has the whole upper part of the screen. The left stays dark
 * behind the copy, the right carries the artwork in its own colour. */
static const gfx_backdrop_t skies[] = {
    [UI_STORE_LAGOON] = {.rgb = {
        {{5, 23, 35}, {6, 33, 54}, {6, 45, 70}, {0, 62, 90}, {0, 36, 68}},
        {{7, 26, 42}, {9, 43, 62}, {9, 74, 103}, {23, 179, 179}, {35, 229, 174}},
        {{1, 5, 11}, {1, 7, 20}, {0, 20, 45}, {14, 54, 105}, {25, 117, 139}}}},
    [UI_STORE_SUNSET] = {.rgb = {
        {{41, 12, 36}, {65, 17, 47}, {92, 24, 58}, {107, 31, 69}, {112, 33, 55}},
        {{45, 15, 42}, {74, 24, 56}, {146, 44, 75}, {254, 117, 74}, {255, 201, 93}},
        {{13, 6, 28}, {27, 16, 40}, {67, 25, 54}, {168, 37, 65}, {237, 61, 43}}}},
    [UI_STORE_ORBIT] = {.rgb = {
        {{14, 10, 40}, {24, 14, 53}, {39, 23, 68}, {51, 30, 101}, {39, 19, 84}},
        {{22, 14, 57}, {43, 24, 87}, {67, 45, 155}, {146, 83, 255}, {221, 100, 220}},
        {{5, 7, 24}, {12, 14, 42}, {37, 17, 90}, {88, 31, 169}, {182, 59, 152}}}},
    [UI_STORE_OCEAN] = {.rgb = {
        {{6, 16, 43}, {5, 27, 53}, {5, 34, 79}, {0, 48, 96}, {3, 37, 87}},
        {{7, 22, 47}, {10, 40, 82}, {15, 69, 142}, {39, 151, 231}, {48, 213, 252}},
        {{3, 4, 17}, {4, 9, 32}, {0, 21, 75}, {20, 59, 163}, {14, 113, 227}}}},
};

/* Short equalizer bars below the sound apps and glints around the game art. */
static void accents(gfx_surface_t *s, const char *id)
{
    if (!strcmp(id, "radio") || !strcmp(id, "music") || !strcmp(id, "synth") ||
        !strcmp(id, "spectrum") || !strcmp(id, "nami") || !strcmp(id, "recorder")) {
        static const uint8_t heights[] = {
            4, 8, 12, 6, 9, 15, 11, 6, 8, 4, 7, 9, 5, 6, 10, 7, 14, 11, 18, 8, 6, 12,
        };
        for (size_t i = 0; i < sizeof heights; i++)
            gfx_rect(s, 154 + 4 * (int)i, 94 - heights[i], 2, heights[i], level(4));
    } else if (!strcmp(id, "gameboy") || !strcmp(id, "nes") || !strcmp(id, "p8") ||
               !strcmp(id, "chat")) {
        static const uint8_t glints[][3] = {
            {161, 30, 2}, {173, 23, 1}, {226, 44, 2}, {215, 26, 1},
            {163, 72, 1}, {181, 82, 2}, {230, 68, 1},
        };
        for (size_t i = 0; i < sizeof glints / sizeof *glints; i++) {
            int x = glints[i][0], y = glints[i][1], r = glints[i][2];
            gfx_rect(s, x - r, y, 2 * r + 1, 1, level(9));
            gfx_rect(s, x, y - r, 1, 2 * r + 1, level(9));
        }
    }
}

static void artwork(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_shelf_t *v)
{
    _Static_assert(UI_STORE_TILES + 1 <= GFX_SPRITES, "shelf and featured app");
    static const uint16_t black[GFX_W];
    /* The dark band begins just under the shorter featured part and runs to the bottom, so
     * it carries the bright row and the dimmed next row cut off at the bottom. */
    static const gfx_picture_t base = {{black, GFX_W, GFX_H - SHELF_BAND, 0}, 0, SHELF_BAND, 0, 0};
    scene->backdrop = &skies[v->theme];
    scene->pictures = &base;
    scene->picture_count = 1;
    const gfx_sprite_image_t *image = ui_tile_art(v->id);
    if (image) {
        accents(s, v->id);
        scene->sprites[scene->sprite_count++] = (gfx_sprite_t){image, 167, 25, 0, GFX_SPRITE_SIDE};
    } else
        gfx_icon(s, v->icon ? v->icon : &gfx_icon_store, GFX_FX(195), GFX_FX(53), GFX_FX(44),
                 level(UI_FOCUS));
}

/* The centre of column k, the first keeping its margin. */
static int grid_x(int k)
{
    return GRID_COL0 + GRID_STEP * k;
}

/* The dimmed next row on the same page, each app's real icon at its own column, cut off by the
 * bottom edge. Drawn with the cheap vector icons, so it costs no sprite and reads as another
 * row of apps waiting just below; Down lands exactly here. */
static void shelf_peek(gfx_surface_t *s, const ui_store_shelf_t *v)
{
    for (int k = 0; k < v->peek_count && k < UI_STORE_PEEK; k++) {
        int x = grid_x(k);
        box(s, GFX_FX(x - 15), GFX_FX(SHELF_PEEK_Y - 14), GFX_FX(30), GFX_FX(30), GFX_FX(8),
            UI_SHEET);
        gfx_icon(s, v->peek[k] ? v->peek[k] : &gfx_icon_store, GFX_FX(x), GFX_FX(SHELF_PEEK_Y),
                 GFX_FX(18), level(UI_SECONDARY));
    }
}

/* The bright row of the grid. The light fades from column to column as the focus glides between
 * them: a tile's nearness to the focus gives its lit ground and its size, so the chosen column is
 * full white at rest and two neighbours share the light while it moves. A change of row rests the
 * focus at once, so the new row shows its chosen tile fully lit from the first frame. */
static void shelf_tiles(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_shelf_t *v)
{
    for (int k = 0; k < v->count && k < UI_STORE_TILES; k++) {
        int x = grid_x(k);
        float d = (float)k - v->focus;
        float near = d < 0 ? d + 1.0f : 1.0f - d; /* 1 at the focus, 0 a column away. */
        if (near < 0.0f)
            near = 0.0f;
        unsigned bg = (unsigned)(near * UI_FOCUS + 0.5f);
        if (bg)
            box(s, GFX_FX(x - 16), GFX_FX(SHELF_Y - 16), GFX_FX(32), GFX_FX(32), GFX_FX(8), bg);
        ui_app_tile(s, scene, v->tiles[k].id, v->tiles[k].icon, x, SHELF_Y,
                    26 + (int)(2.0f * near + 0.5f), bg);
    }
}

/* Two lines under the app name. */
static void caption(gfx_surface_t *s, const char *t)
{
    const gfx_font_t *font = &gfx_font_inter_12_500;
    gfx_style_t style = ui_style(font, UI_FOCUS, GFX_LEFT);
    size_t n = strlen(t), fit = gfx_text_fit(font, t, n, 0, 150);
    if (fit == n) {
        gfx_text(s, 11, 53, t, n, &style);
        return;
    }
    size_t k = fit;
    while (k && t[k] != ' ')
        k--;
    fit = k ? k : fit;
    gfx_text(s, 11, 48, t, fit, &style);
    while (fit < n && t[fit] == ' ')
        fit++;
    gfx_text_ellipsis(s, 11, 60, t + fit, n - fit, 150, &style);
}

void ui_store_shelf(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_shelf_t *v)
{
    artwork(s, scene, v);
    ui_status(s, &v->status);
    int x = 11 + text(s, 11, 17, v->title, 76, UI_FONT_STATUS, UI_FOCUS, GFX_LEFT);
    gfx_icon(s, &gfx_icon_search, GFX_FX(x + 17), GFX_FX(12), GFX_FX(11), level(UI_ROW_ICON));
    text(s, x + 27, 17, v->search, 56, UI_FONT_STATUS, UI_ROW_ICON, GFX_LEFT);
    int edge = 177 - aside(&v->status);
    int w = text(s, edge - 7, 17, v->pages, 32, UI_FONT_STATUS, UI_FOCUS, GFX_RIGHT);
    if (w) {
        for (int i = 0; i <= 3; i++) {
            if (v->previous)
                gfx_rect(s, edge - i, 6 + i, 2 * i + 1, 1, level(UI_FOCUS));
            if (v->next)
                gfx_rect(s, edge - i, 17 - i, 2 * i + 1, 1, level(UI_FOCUS));
        }
    }
    /* The smaller strong font for every name, so a descender like the tail of ę never reaches
     * into the caption below. */
    text(s, 10, 34, v->name, 154, UI_FONT_VALUE_STRONG, UI_FOCUS, GFX_LEFT);
    caption(s, v->summary);
    /* The featured part is drawn shorter so the bright row and the dimmed next row fit beneath
     * it, with a little background left between the button and the first tile. */
    int width = min(156, gfx_text_width(UI_FONT_STATUS, v->action, strlen(v->action), 0) + 22);
    box(s, GFX_FX(10), GFX_FX(65), GFX_FX(width), GFX_FX(17), GFX_FX(9), UI_FOCUS);
    text(s, 10 + width / 2, 77, v->action, width - 12, UI_FONT_STATUS, UI_BACKGROUND, GFX_CENTER);
    text(s, 18 + width, 77, v->value, 164 - width, UI_FONT_STATUS, UI_FOCUS, GFX_LEFT);
    if (v->more) {
        /* A page's last row with another page behind it: say how many apps wait, centred and
         * clear of the tile above, with a small arrow down after the words. */
        int tw = gfx_text_width(UI_FONT_STATUS, v->more, strlen(v->more), 0);
        int left = (GFX_W - (tw + 10)) / 2;
        text(s, left, SHELF_MORE_Y, v->more, tw + 2, UI_FONT_STATUS, UI_SECONDARY, GFX_LEFT);
        for (int i = 0; i <= 3; i++)
            gfx_rect(s, left + tw + 5 - i, SHELF_MORE_Y - 3 - i, 2 * i + 1, 1, level(UI_SECONDARY));
    } else
        shelf_peek(s, v);
    shelf_tiles(s, scene, v);
}

void ui_store_list(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_list_t *l)
{
    ui_status(s, &l->status);
    int moved = aside(&l->status);
    int w = text(s, 182 - moved, 18, l->position, 55, UI_FONT_STATUS, UI_STATUS, GFX_RIGHT);
    gfx_icon(s, &gfx_icon_search, GFX_FX(18), GFX_FX(13), GFX_FX(13), level(UI_FOCUS));
    int width = 149 - moved - w;
    const char *query = l->search, *end = query + strlen(query);
    while (query < end && gfx_text_width(UI_FONT_ROW_FOCUS, query, end - query, 0) > width - 5)
        gfx_utf8(&query, end);
    int used = text(s, 29, 18, query, width, UI_FONT_ROW_FOCUS, UI_FOCUS, GFX_LEFT);
    gfx_rect(s, 31 + used, 6, 2, 15, level(UI_FOCUS));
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
                 const gfx_icon_t *icon, const char *name, const char *author, const char *line)
{
    ui_status(s, status);
    ui_app_tile(s, scene, id, icon, 31, 44, 42, UI_BACKGROUND);
    const gfx_font_t *font = gfx_text_width(UI_FONT_TITLE, name, strlen(name), 0) <= 170
                                 ? UI_FONT_TITLE
                                 : UI_FONT_ROW_FOCUS;
    text(s, 60, 37, name, 170, font, UI_FOCUS, GFX_LEFT);
    /* On a line of its own, as a name and a version seldom fit in one, and either may be long. */
    text(s, 60, 51, author, 170, UI_FONT_STATUS, UI_ROW_ICON, GFX_LEFT);
    text(s, 60, 64, line, 170, UI_FONT_STATUS, UI_STATUS, GFX_LEFT);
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
    head(s, scene, &a->status, a->id, a->icon, a->name, a->author, a->line);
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
    head(s, scene, &p->status, p->id, p->icon, p->name, p->author, p->line);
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
    text(s, 12, 20, n->title, ui_status_room(&n->status) - 2, UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    if (n->icon)
        gfx_icon(s, n->icon, GFX_FX(120), GFX_FX(49), GFX_FX(33), level(UI_FOCUS));
    else
        ui_app_tile(s, scene, "@store", &gfx_icon_store, 120, 51, 42, UI_BACKGROUND);
    text(s, 120, 91, n->line, 224, UI_FONT_ROW_FOCUS, UI_FOCUS, GFX_CENTER);
    if (n->action)
        buttons(s, n->action, NULL, 0);
}
