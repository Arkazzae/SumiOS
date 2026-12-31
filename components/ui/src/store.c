#include "ui/store.h"

#include <stdio.h>

#include "draw.h"
#include "gfx/color.h"
#include "skies.h"
#include "tiles.h"

enum { TOP = 27, PITCH = 36, BUTTON_Y = 105 };

enum {
    LEFT = 11,    /* Of the words about the chosen app. */
    WORDS = 156,  /* Their width, up to the artwork. */
    BAND_Y = 85,  /* The shelf is on black from here on. */
    TILE_X = 26,  /* The middle of the first tile, */
    TILE_Y = 103, /* and of the row. */
    CARD_X = 12,  /* The first card, */
    CARD_Y = 87,  /* and the top of the row. */
    PILL_Y = 65,
    PILL_H = 17,
    NEXT_Y = 131, /* The baseline of the name of the next shelf. */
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

const gfx_backdrop_t *ui_store_sky(const char *id)
{
    int i = ui_tile_place(id);
    return i < 0 ? &calm_sky : &skies[i];
}

/* A row of a card in the main colour of that backdrop. */
static const uint16_t *field_of(const char *id)
{
    int i = ui_tile_place(id);
    return i < 0 ? calm_field : fields[i];
}

void ui_store_blend(gfx_backdrop_t *out, const gfx_backdrop_t *from, const gfx_backdrop_t *to,
                    ui_frac_t part)
{
    int k = max(0, min((part + 128) >> 8, 256));
    for (size_t i = 0; i < sizeof out->rgb; i++) {
        int a = (&from->rgb[0][0][0])[i], b = (&to->rgb[0][0][0])[i];
        (&out->rgb[0][0][0])[i] = (uint8_t)((a * (256 - k) + b * k + 128) >> 8);
    }
}

static int whole(float v)
{
    return (int)(v < 0 ? v - .5f : v + .5f);
}

static int width_of(const gfx_font_t *font, const char *t)
{
    return t ? gfx_text_width(font, t, strlen(t), 0) : 0;
}

enum { CAPTION = 150 }; /* The width of the two lines under the name. */

/* The bytes of the first line. */
static size_t first_line(const char *t)
{
    size_t n = strlen(t), fit = gfx_text_fit(&gfx_font_inter_12_500, t, n, 0, CAPTION), k = fit;
    while (fit < n && k && t[k] != ' ')
        k--;
    return k ? k : fit;
}

bool ui_store_caption_fits(const char *t)
{
    t += first_line(t);
    return width_of(&gfx_font_inter_12_500, t + (*t == ' ')) <= CAPTION;
}

/* Returns the width of the longer line. */
static int caption(gfx_surface_t *s, const char *t)
{
    gfx_style_t style = ui_style(&gfx_font_inter_12_500, UI_FOCUS, GFX_LEFT);
    size_t fit = first_line(t);
    int w = gfx_text(s, LEFT + 1, 49, t, fit, &style);
    t += fit;
    t += *t == ' ';
    return *t ? max(w, gfx_text_ellipsis(s, LEFT + 1, 61, t, strlen(t), CAPTION, &style)) : w;
}

/* The button and what is beside it. Black lies under the button, so that no colour shows through
 * its letters. Returns where the words end. */
static int pill(gfx_surface_t *s, const ui_store_shelf_t *v, ui_store_layers_t *l)
{
    int width = min(WORDS, width_of(UI_FONT_STATUS, v->action) + 22);
    l->sheet =
        (gfx_round_t){GFX_FX(LEFT), GFX_FX(PILL_Y), GFX_FX(width), GFX_FX(PILL_H), GFX_FX(9)};
    gfx_round(s, &l->sheet, level(v->aside ? UI_BUTTON : UI_FOCUS));
    text(s, LEFT + width / 2, PILL_Y + 12, v->action, width - 12, UI_FONT_STATUS,
         v->aside ? UI_FOCUS : UI_BACKGROUND, GFX_CENTER);
    /* Whole or not at all: a wide button may leave no room for it. */
    int x = LEFT + 8 + width, room = LEFT + (v->id ? WORDS + 4 : CAPTION - 6) - x;
    if (width_of(UI_FONT_STATUS, v->value) > room)
        return LEFT + width;
    return x + text(s, x, PILL_Y + 12, v->value, room, UI_FONT_STATUS, UI_FOCUS, GFX_LEFT);
}

/* A cover goes only as far to black as its own colours need for white letters at 7:1, and only as
 * far to the right as the words. One pixel in a hundred may stay lighter. */
static void shade(ui_store_layers_t *l, const ui_store_cover_t *c, int to)
{
    l->cover = (gfx_cover_t){
        c->picture, c->palette, l->rows, cover_floor, cover_ramp + GFX_W - to, UI_GAMES_COVER_ROWS};
    if (l->shaded == c && l->shaded_to == to)
        return;
    l->shaded = c;
    l->shaded_to = (int16_t)to;
    enum { FULL_Y = 24, FROM = 128, STEP = 10, MOST = 243 };
    for (int k = FROM;; k = min(k + STEP, MOST)) {
        for (int y = 0; y < UI_GAMES_COVER_ROWS; y++)
            l->rows[y] = (uint8_t)(k * min(y, FULL_Y) / FULL_Y);
        int light = 0, all = 0;
        for (int y = 22; y < 82; y += 2)
            for (int x = LEFT; x < to; x += 2, all++) {
                int dark = max(l->rows[y] * l->cover.columns[x] / 256, cover_floor[y]);
                light += dark < c->dark[c->picture[y * (GFX_W / 2) + x / 2] >> (x & 1) * 4 & 15];
            }
        if (k == MOST || light * 100 < all)
            return;
    }
}

static void art(gfx_scene_t *scene, const char *id, int x, int y)
{
    const gfx_sprite_image_t *image = ui_tile_art(id);
    if (image && scene->sprite_count < GFX_SPRITES)
        scene->sprites[scene->sprite_count++] =
            (gfx_sprite_t){image, (int16_t)x, (int16_t)y, 0, GFX_SPRITE_SIDE};
}

/* The chosen app from its cover or artwork, before anything of the row takes a sprite. */
static void artwork(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_shelf_t *v,
                    ui_store_layers_t *l)
{
    static const uint16_t black[GFX_W];
    scene->pictures = l->pictures;
    scene->picture_count = 0;
    if (v->cover) {
        scene->cover = &l->cover;
        return;
    }
    scene->backdrop = l->sky;
    l->pictures[scene->picture_count++] =
        (gfx_picture_t){{black, GFX_W, GFX_H - BAND_Y, 0}, 0, BAND_Y, 0, 0};
    if (!v->id) {
        art(scene, v->behind[1], 183 + v->slide, 17);
        art(scene, v->behind[0], 160 + v->slide / 2, 27);
    } else if (ui_tile_art(v->id)) {
        art(scene, v->id, 169 + v->slide, 25);
    } else {
        gfx_icon(s, v->icon ? v->icon : &gfx_icon_store, GFX_FX(197 + v->slide), GFX_FX(53),
                 GFX_FX(44), level(UI_FOCUS));
    }
}

/* The light fades from tile to tile as it glides between them: how near a tile is gives its lit
 * ground and its size. */
static void tiles(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_shelf_t *v)
{
    /* What is cut by the edge comes last: past the last sprite a tile has its plain icon. */
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < v->count; k++) {
            const ui_store_place_t *p = &v->places[k];
            int x = TILE_X + UI_STORE_TILE_STEP * (v->first + k) - v->offset,
                y = TILE_Y + max(v->rise, -2);
            bool edge = x < 6 || x > GFX_W - 6;
            if (x < -16 || x > GFX_W + 16 || edge != (pass == 1))
                continue;
            float d = (float)(v->first + k) - v->focus, near = d < 0 ? d + 1 : 1 - d;
            unsigned bg = v->aside || near < 0 ? 0 : (unsigned)(near * UI_FOCUS + .5f);
            int size = 26 + (near > 0 ? (int)(2 * near + .5f) : 0);
            if (bg)
                box(s, GFX_FX(x - 16), GFX_FX(y - 16), GFX_FX(32), GFX_FX(32), GFX_FX(8), bg);
            if (p->id) {
                ui_app_tile(s, scene, p->id, p->icon, x, y, size, bg);
                continue;
            }
            char number[8];
            snprintf(number, sizeof number, "%d", v->updates);
            if (bg < UI_SHEET)
                box(s, GFX_FX(x - 13), GFX_FX(y - 13), GFX_FX(26), GFX_FX(26), GFX_FX(7), UI_SHEET);
            text(s, x, y + 6, number, 26, UI_FONT_APP, bg > 7 ? UI_BACKGROUND : UI_FOCUS,
                 GFX_CENTER);
        }
}

/* As the row of the Games screen, with the ring around the chosen one. */
static void cards(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_shelf_t *v,
                  ui_store_layers_t *l)
{
    static const uint16_t black[64];
    int y = CARD_Y + max(v->rise, -3);
    if (!v->aside) {
        gfx_fx_t x = GFX_FX(CARD_X - v->offset) + (gfx_fx_t)(v->focus * UI_STORE_CARD_STEP * 256);
        box(s, x - GFX_FX(3), GFX_FX(y - 3), GFX_FX(63), GFX_FX(38), GFX_FX(7), UI_FOCUS);
        box(s, x - GFX_FX(1.2), GFX_FX(y - 1.2), GFX_FX(59.4), GFX_FX(34.4), GFX_FX(5.6),
            UI_BACKGROUND);
        l->pictures[scene->picture_count++] = (gfx_picture_t){
            {black, 59, 34, 0}, (int16_t)(((x + 128) >> 8) - 1), (int16_t)(y - 1), GFX_FX(5.6), 0};
    }
    for (int k = 0; k < v->count; k++) {
        const ui_store_place_t *p = &v->places[k];
        int x = CARD_X + UI_STORE_CARD_STEP * (v->first + k) - v->offset;
        if (x <= -UI_GAMES_SMALL_W || x >= GFX_W)
            continue;
        const uint16_t *field = field_of(p->id);
        l->pictures[scene->picture_count++] =
            (gfx_picture_t){{p->cover ? p->cover->small : field, UI_GAMES_SMALL_W, UI_GAMES_SMALL_H,
                             p->cover ? UI_GAMES_SMALL_W : 0},
                            (int16_t)x,
                            (int16_t)y,
                            GFX_FX(4),
                            0};
        if (p->cover)
            continue;
        const gfx_sprite_image_t *image = ui_tile_art(p->id);
        if (image && scene->sprite_count < GFX_SPRITES)
            scene->sprites[scene->sprite_count++] =
                (gfx_sprite_t){image, (int16_t)(x + 15), (int16_t)(y + 2), field[0], 28};
        else
            gfx_icon(s, p->icon ? p->icon : &gfx_icon_store, GFX_FX(x + 29), GFX_FX(y + 16),
                     GFX_FX(20), level(UI_FOCUS));
    }
}

/* The list of shelves is one step to the left of the first app: three lines say so. */
static void heading(gfx_surface_t *s, const ui_store_shelf_t *v)
{
    ui_status(s, &v->status);
    for (int i = 0; i < 3; i++)
        gfx_rect(s, 12, 8 + 4 * i, i == 2 ? 6 : 10, 2, level(UI_ROW_ICON));
    int right = 184 - aside(&v->status);
    int position = width_of(UI_FONT_STATUS, v->position);
    int x = 28 +
            text(s, 28, 17, v->title, right - 36 - position, UI_FONT_STATUS, UI_ROW_ICON, GFX_LEFT);
    if (position)
        right -= 10 + text(s, right, 17, v->position, 60, UI_FONT_STATUS, UI_ROW_ICON, GFX_RIGHT);
    /* Typing searches whether the word has room or not. */
    int word = width_of(UI_FONT_STATUS, v->search);
    if (x + 27 + word > right)
        return;
    gfx_icon(s, &gfx_icon_search, GFX_FX(x + 18), GFX_FX(12), GFX_FX(11), level(UI_ROW_ICON));
    text(s, x + 27, 17, v->search, word, UI_FONT_STATUS, UI_ROW_ICON, GFX_LEFT);
}

void ui_store_shelf(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_shelf_t *v,
                    ui_store_layers_t *l)
{
    artwork(s, scene, v, l);
    heading(s, v);
    const gfx_font_t *font =
        width_of(UI_FONT_APP, v->name) <= WORDS ? UI_FONT_APP : UI_FONT_VALUE_STRONG;
    int end = LEFT + text(s, LEFT, 35, v->name, WORDS, font, UI_FOCUS, GFX_LEFT);
    end = max(end, LEFT + 1 + caption(s, v->caption));
    end = max(end, pill(s, v, l));
    if (v->cover)
        shade(l, v->cover, end);

    gfx_rect_t clip = s->clip;
    if (v->rise)
        gfx_surface_clip(s, &(gfx_rect_t){0, BAND_Y - 1, GFX_W, GFX_H - BAND_Y + 1});
    if (v->wide)
        cards(s, scene, v, l);
    else
        tiles(s, scene, v);
    s->clip = clip;
    if (v->aside)
        return;
    scene->sheet = &l->sheet;
    if (v->next && v->rise < 6) {
        for (int i = 0; i <= 3; i++)
            gfx_rect(s, 12 + i, NEXT_Y - 6 + i, 7 - 2 * i, 1, level(UI_STATUS));
        text(s, 24, NEXT_Y, v->next, 160, UI_FONT_STATUS, UI_STATUS, GFX_LEFT);
        text(s, 228, NEXT_Y, v->next_count, 40, UI_FONT_STATUS, UI_SECONDARY, GFX_RIGHT);
    }
}

void ui_store_menu(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_menu_t *m,
                   ui_store_layers_t *l)
{
    enum { X = 4, Y = 4, W = 166, H = 127, ROW = UI_STORE_MENU_ROW, INSIDE = 7 };
    int x = X - whole((1 - m->in) * (W + X));
    l->sheet = (gfx_round_t){GFX_FX(x), GFX_FX(Y), GFX_FX(W), GFX_FX(H), GFX_FX(14)};
    scene->sheet = &l->sheet; /* Nothing of the shelf shows through. */
    gfx_round(s, &l->sheet, level(UI_SHEET));
    gfx_rect_t clip = s->clip;
    gfx_surface_clip(s, &(gfx_rect_t){0, INSIDE, GFX_W, GFX_H - 2 * INSIDE});
    for (int k = 0; k < m->count; k++) {
        int cy = INSIDE + ROW / 2 + ROW * k - m->shift;
        bool on = m->first + k == m->selected;
        if (on)
            box(s, GFX_FX(x + 4), GFX_FX(cy - ROW / 2), GFX_FX(W - 8), GFX_FX(ROW), GFX_FX(8),
                UI_FOCUS);
        int w = text(s, x + W - 12, cy + 4, m->rows[k].count, 30, UI_FONT_STATUS,
                     on ? UI_ON_FOCUS_SECONDARY : UI_STATUS, GFX_RIGHT);
        text(s, x + 12, cy + 5, m->rows[k].name, W - 30 - w,
             on ? UI_FONT_VALUE_STRONG : UI_FONT_VALUE, on ? UI_BACKGROUND : UI_FOCUS, GFX_LEFT);
    }
    s->clip = clip;
}

/* Every app of a run is a tile: grey while it waits, in colour once it has its new version. */
static void queue(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_turns_t *q, int count, int y)
{
    for (int k = 0; k < count; k++) {
        int x = 25 + 38 * k;
        bool runs = q[k].turn == UI_STORE_RUNS;
        if (runs)
            box(s, GFX_FX(x - 16), GFX_FX(y - 16), GFX_FX(32), GFX_FX(32), GFX_FX(8), UI_FOCUS);
        if (q[k].turn != UI_STORE_WAITS) {
            ui_app_tile(s, scene, q[k].id, q[k].icon, x, y, runs ? 28 : 26, runs ? UI_FOCUS : 0);
            continue;
        }
        box(s, GFX_FX(x - 13), GFX_FX(y - 13), GFX_FX(26), GFX_FX(26), GFX_FX(7), UI_SHEET);
        gfx_icon(s, q[k].icon ? q[k].icon : &gfx_icon_store, GFX_FX(x), GFX_FX(y), GFX_FX(17),
                 level(UI_SECONDARY));
    }
}

enum { QUEUE_Y = 103 };

void ui_store_run(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_run_t *r)
{
    int v = max(0, min(r->percent, 100));
    char value[8];
    snprintf(value, sizeof value, "%d%%", v);
    ui_status(s, &r->status);
    text(s, 184 - aside(&r->status), 17, r->position, 60, UI_FONT_STATUS, UI_STATUS, GFX_RIGHT);
    text(s, 12, 41, r->name, 216, UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    text(s, 12, 56, r->line, 216, UI_FONT_STATUS, UI_ROW_ICON, GFX_LEFT);
    box(s, GFX_FX(12), GFX_FX(63), GFX_FX(216), GFX_FX(7), GFX_FX(4), UI_SHEET);
    if (v)
        box(s, GFX_FX(12), GFX_FX(63), max(GFX_FX(7), GFX_FX(216) * v / 100), GFX_FX(7), GFX_FX(4),
            UI_FOCUS);
    int w = text(s, 228, 84, value, 50, UI_FONT_VALUE_STRONG, UI_FOCUS, GFX_RIGHT);
    text(s, 12, 83, r->what, 212 - w, UI_FONT_STATUS, UI_STATUS, GFX_LEFT);
    queue(s, scene, r->queue, r->count, QUEUE_Y);
    text(s, 120, NEXT_Y, r->esc, 216, UI_FONT_STATUS, UI_SECONDARY, GFX_CENTER);
}

void ui_store_list(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_list_t *l)
{
    ui_status(s, &l->status);
    int moved = aside(&l->status);
    int w = text(s, 182 - moved, 18, l->position, 55, UI_FONT_STATUS, UI_STATUS, GFX_RIGHT);
    if (l->title) {
        text(s, 12, 18, l->title, 170 - moved - w, UI_FONT_ROW_FOCUS, UI_FOCUS, GFX_LEFT);
    } else {
        gfx_icon(s, &gfx_icon_search, GFX_FX(18), GFX_FX(13), GFX_FX(13), level(UI_FOCUS));
        int width = 149 - moved - w;
        const char *query = l->search, *end = query + strlen(query);
        while (query < end && gfx_text_width(UI_FONT_ROW_FOCUS, query, end - query, 0) > width - 5)
            gfx_utf8(&query, end);
        int used = text(s, 29, 18, query, width, UI_FONT_ROW_FOCUS, UI_FOCUS, GFX_LEFT);
        gfx_rect(s, 31 + used, 6, 2, 15, level(UI_FOCUS));
    }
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

/* `first` is the width of the first of two. */
static void buttons(gfx_surface_t *s, const char *const label[2], int first, int selected)
{
    for (int i = 0; i < (label[1] ? 2 : 1); i++) {
        int x = i ? 10 + first : 6, width = !label[1] ? 228 : i ? 224 - first : first;
        bool on = i == selected;
        box(s, GFX_FX(x), GFX_FX(BUTTON_Y + !on), GFX_FX(width), GFX_FX(on ? 28 : 26),
            GFX_FX(10), on ? UI_FOCUS : UI_CARD);
        text(s, x + width / 2, BUTTON_Y + 19, label[i], width - 8,
             on ? UI_FONT_ROW_FOCUS : UI_FONT_ROW, on ? UI_BACKGROUND : UI_FOCUS, GFX_CENTER);
    }
}

void ui_store_result(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_result_t *r,
                     ui_store_layers_t *l)
{
    /* The queue comes out from behind the buttons, and nothing of it shows through them. */
    l->sheet = (gfx_round_t){GFX_FX(6), GFX_FX(BUTTON_Y), GFX_FX(228), GFX_FX(28), GFX_FX(10)};
    scene->sheet = &l->sheet;
    ui_status(s, &r->status);
    text(s, 12, 41, r->title, 220, UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    text(s, 12, 57, r->line, 216, UI_FONT_STATUS, UI_ROW_ICON, GFX_LEFT);
    queue(s, scene, r->queue, r->count, QUEUE_Y + 1 - whole(23 * r->lift));
    buttons(s, r->buttons, max(140, width_of(UI_FONT_ROW_FOCUS, r->buttons[0]) + 8), r->selected);
}

void ui_store_app(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_app_t *a)
{
    head(s, scene, &a->status, a->id, a->icon, a->name, a->author, a->line);
    if (a->note || a->summary)
        summary(s, a->note ? a->note : a->summary, a->note != NULL);
    text(s, 12, 89, a->hint, 216, UI_FONT_VALUE, UI_SECONDARY, GFX_LEFT);
    buttons(s, a->buttons, 112, a->selected);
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
        buttons(s, (const char *const[2]){n->action}, 0, 0);
}
