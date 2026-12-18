/* The Games screen behind the Games tile: the chosen game on its cover, and a row of small covers
 * under it with Store at the end. */
#pragma once

#include "gfx/path.h"
#include "gfx/stream.h"
#include "ui/theme.h"

enum {
    UI_GAMES_PLACES = 5,       /* Of the row on the screen at once, some of them in part. */
    UI_GAMES_STEP = 68,        /* From one place of the row to the next, in px. */
    UI_GAMES_COVER_ROWS = 100, /* Of the cover, above the row. */
    UI_GAMES_SMALL_W = 57,
    UI_GAMES_SMALL_H = 32,
};

/* A place of the row. */
typedef struct {
    const uint16_t *cover;  /* The small cover, UI_GAMES_SMALL_W x UI_GAMES_SMALL_H, or NULL. */
    const gfx_icon_t *icon; /* Without a cover, on a grey field. */
    const char *label;      /* Store: a word on the grey field. NULL for nothing in this place. */
    bool used;
} ui_games_place_t;

typedef struct {
    const char *title, *time; /* At the top. The time may be NULL. */
    const char *name;         /* Of the chosen game, or of Store. */
    const char *play;         /* The word on the button, or NULL for no button. */
    const char *played;       /* Beside the button, or NULL. */
    /* The chosen game's cover: 16 colours and the picture as in sdk/package.h, of which the rows
     * above the row show. NULL for a grey field with `icon` large at the right. */
    const uint16_t *palette;
    const uint8_t *picture;
    const gfx_icon_t *icon;
    /* Place k of the row is at x = 12 + 68 * k - `offset`. The ring is around place `ring`,
     * which may be between two while it moves. places[0] is place `first`. */
    gfx_fx_t offset;
    ui_frac_t ring;
    int first;
    ui_games_place_t places[UI_GAMES_PLACES];
} ui_games_t;

/* What lies under the white layer while a frame is sent: the cover, a black plate under the ring,
 * the small covers, and black under the button. */
typedef struct {
    gfx_cover_t cover;
    gfx_picture_t pictures[UI_GAMES_PLACES + 1];
    gfx_round_t button;
} ui_games_layers_t;

/* The white layer. */
void ui_games(gfx_surface_t *s, const ui_games_t *g);

/* The rest of the scene, which points into `layers` and `g`'s pictures. */
void ui_games_scene(const ui_games_t *g, ui_games_layers_t *layers, gfx_scene_t *scene);
