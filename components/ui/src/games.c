#include "ui/games.h"

#include "draw.h"

enum {
    MARGIN = 12,
    ROW_Y = 98,
    ICON_X = 190, /* The middle of the large icon of a game without a cover. */
    ICON_Y = 52,
    ICON = 48,
    SMALL_ICON = 20,
};

/* How much darker the cover is where the words lie on it: towards the bottom left, black at the
 * row, and a little at the top. With k = max(a(y) * b(x), c(y)), from 0 for as it is to 1 for
 * black: a(y) = 0.92 * clamp((y - 26) / 62, 0, 1) b(x) = clamp(1.25 - x / 300, 0.45, 1) c(y) =
 * max(clamp((y - 70) / 30, 0, 1) ^ 1.4, 0.45 * clamp(1 - y / 26, 0, 1)) Each table holds 256 times
 * its function, at most 255, so that every computer draws the same. */
static const uint8_t shade_rows[UI_GAMES_COVER_ROWS] = {
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   4,   8,   11,  15,  19,  23,  27,
    30,  34,  38,  42,  46,  49,  53,  57,  61,  65,  68,  72,  76,  80,  84,  87,  91,
    95,  99,  103, 106, 110, 114, 118, 122, 125, 129, 133, 137, 141, 144, 148, 152, 156,
    160, 163, 167, 171, 175, 179, 182, 186, 190, 194, 198, 201, 205, 209, 213, 217, 220,
    224, 228, 232, 236, 236, 236, 236, 236, 236, 236, 236, 236, 236, 236, 236,
};
static const uint8_t shade_floor[UI_GAMES_COVER_ROWS] = {
    115, 111, 106, 102, 97,  93,  89,  84,  80,  75,  71,  66,  62,  58,  53,  49, 44,
    40,  35,  31,  27,  22,  18,  13,  9,   4,   0,   0,   0,   0,   0,   0,   0,  0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  0,
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,  0,
    0,   0,   0,   2,   6,   10,  15,  21,  27,  33,  40,  47,  55,  63,  71,  79, 88,
    97,  106, 116, 125, 135, 145, 155, 166, 176, 187, 198, 210, 221, 232, 244,
};
static const uint8_t shade_columns[GFX_W] = {
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 254, 253, 253, 252, 251, 250, 249, 248, 247, 247, 246, 245, 244, 243, 242, 241, 241, 240,
    239, 238, 237, 236, 236, 235, 234, 233, 232, 231, 230, 230, 229, 228, 227, 226, 225, 224, 224,
    223, 222, 221, 220, 219, 218, 218, 217, 216, 215, 214, 213, 212, 212, 211, 210, 209, 208, 207,
    207, 206, 205, 204, 203, 202, 201, 201, 200, 199, 198, 197, 196, 195, 195, 194, 193, 192, 191,
    190, 189, 189, 188, 187, 186, 185, 184, 183, 183, 182, 181, 180, 179, 178, 177, 177, 176, 175,
    174, 173, 172, 172, 171, 170, 169, 168, 167, 166, 166, 165, 164, 163, 162, 161, 160, 160, 159,
    158, 157, 156, 155, 154, 154, 153, 152, 151, 150, 149, 148, 148, 147, 146, 145, 144, 143, 143,
    142, 141, 140, 139, 138, 137, 137, 136, 135, 134, 133, 132, 131, 131, 130, 129, 128, 127, 126,
    125, 125, 124, 123, 122, 121, 120, 119, 119, 118, 117, 116,
};

/* A picture whose every row is this one: black, under the ring. */
static const uint16_t black[64];

static gfx_fx_t place_x(const ui_games_t *g, int k)
{
    return GFX_FX(MARGIN + UI_GAMES_STEP * k) - g->offset;
}

static gfx_fx_t ring_x(const ui_games_t *g)
{
    return GFX_FX(MARGIN) + (gfx_fx_t)(((int64_t)g->ring * UI_GAMES_STEP * 256) >> 16) - g->offset;
}

static int whole(gfx_fx_t x)
{
    return (x + 128) >> 8;
}

static void place(gfx_surface_t *s, const ui_games_place_t *p, gfx_fx_t x)
{
    gfx_fx_t y = GFX_FX(ROW_Y), w = GFX_FX(UI_GAMES_SMALL_W), h = GFX_FX(UI_GAMES_SMALL_H);
    if (p->label) {
        gfx_style_t word = ui_style(&gfx_font_inter_12_500, UI_FOCUS, GFX_CENTER);
        box(s, x, y, w, h, GFX_FX(5), UI_CARD);
        label(s, whole(x) + 28, ROW_Y + 20, p->label, UI_GAMES_SMALL_W - 4, &word);
    } else if (!p->cover) {
        box(s, x, y, w, h, GFX_FX(4), UI_CARD);
        if (p->icon)
            gfx_icon(s, p->icon, x + w / 2, y + h / 2, GFX_FX(SMALL_ICON), level(UI_FOCUS));
    }
}

static int extra_width(const char *action)
{
    int extra = gfx_text_width(UI_FONT_VALUE_STRONG, action, strlen(action), 0) - 32;
    return extra < 0 ? 0 : extra > 32 ? 32 : extra;
}

void ui_games(gfx_surface_t *s, const ui_games_t *g)
{
    gfx_style_t small = ui_style(&gfx_font_inter_12_500, UI_FOCUS, GFX_LEFT);
    int name_width = GFX_W - 2 * MARGIN;
    if (!g->picture) {
        gfx_rect(s, 0, 0, GFX_W, UI_GAMES_COVER_ROWS, level(UI_CARD));
        if (g->icon)
            gfx_icon(s, g->icon, GFX_FX(ICON_X), GFX_FX(ICON_Y), GFX_FX(ICON), level(UI_FOCUS));
        name_width = ICON_X - ICON / 2 - 8 - MARGIN;
    }
    label(s, MARGIN, 17, g->title, 150, &small);
    if (g->time) {
        small.align = GFX_RIGHT;
        label(s, GFX_W - MARGIN, 17, g->time, 60, &small);
        small.align = GFX_LEFT;
    }
    gfx_style_t name = ui_style(UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    label(s, MARGIN, 59, g->name, name_width, &name);
    if (g->play) {
        gfx_style_t word = ui_style(UI_FONT_VALUE_STRONG, UI_BACKGROUND, GFX_LEFT);
        int wider = extra_width(g->play);
        box(s, GFX_FX(MARGIN), GFX_FX(66), GFX_FX(62 + wider), GFX_FX(22), GFX_FX(11), UI_FOCUS);
        gfx_point_t triangle[3] = {
            {GFX_FX(25), GFX_FX(72)}, {GFX_FX(25), GFX_FX(82)}, {GFX_FX(33), GFX_FX(77)}};
        gfx_polygon(s, triangle, 3, level(UI_BACKGROUND));
        label(s, 38, 82, g->play, 32 + wider, &word);
        label(s, 84 + wider, 82, g->played, GFX_W - MARGIN - 84 - wider, &small);
    }

    /* The ring first: its inside is cleared, and the place is drawn into it. */
    gfx_fx_t x = ring_x(g);
    box(s, x - GFX_FX(3), GFX_FX(95), GFX_FX(63), GFX_FX(38), GFX_FX(7), UI_FOCUS);
    box(s, x - GFX_FX(1.2), GFX_FX(96.8), GFX_FX(59.4), GFX_FX(34.4), GFX_FX(5.6), UI_BACKGROUND);
    for (int k = 0; k < UI_GAMES_PLACES; k++)
        if (g->places[k].used)
            place(s, &g->places[k], GFX_FX(whole(place_x(g, g->first + k))));
}

void ui_games_scene(const ui_games_t *g, ui_games_layers_t *layers, gfx_scene_t *scene)
{
    int n = 0;
    if (g->picture) {
        layers->cover = (gfx_cover_t){g->picture,  g->palette,    shade_rows,
                                      shade_floor, shade_columns, UI_GAMES_COVER_ROWS};
        scene->cover = &layers->cover;
    }
    /* Under the gap inside the ring, which crosses the bottom rows of the cover. */
    layers->pictures[n++] =
        (gfx_picture_t){{black, 59, 34, 0}, (int16_t)(whole(ring_x(g)) - 1), 97, GFX_FX(5.6), 0};
    for (int k = 0; k < UI_GAMES_PLACES; k++) {
        const ui_games_place_t *p = &g->places[k];
        if (p->used && p->cover && !p->label)
            layers->pictures[n++] =
                (gfx_picture_t){{p->cover, UI_GAMES_SMALL_W, UI_GAMES_SMALL_H, UI_GAMES_SMALL_W},
                                (int16_t)whole(place_x(g, g->first + k)),
                                ROW_Y,
                                GFX_FX(4),
                                0};
    }
    scene->pictures = layers->pictures;
    scene->picture_count = (uint8_t)n;
    if (g->play) {
        layers->button =
            (gfx_round_t){GFX_FX(MARGIN), GFX_FX(66), GFX_FX(62 + extra_width(g->play)),
                          GFX_FX(22), GFX_FX(11)};
        scene->sheet = &layers->button;
    }
}
