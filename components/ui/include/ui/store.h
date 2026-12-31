/* The native Store. App artwork comes from the same atlas as the launcher. */
#pragma once

#include "gfx/path.h"
#include "gfx/stream.h"
#include "ui/games.h"
#include "ui/status.h"
#include "ui/theme.h"

enum {
    UI_STORE_ROWS = 3,
    UI_STORE_PLACES = 6, /* Of a shelf on the screen at once, some of them in part. */
    UI_STORE_TILE_STEP = 52,
    UI_STORE_CARD_STEP = UI_GAMES_STEP,
    UI_STORE_MENU_ROWS = 5,
    UI_STORE_MENU_ROW = 24, /* The height of one. */
    UI_STORE_QUEUE = 6,     /* Tiles of a run at once. */
    /* The covers of a wide shelf on the screen at once, the ring, and the ground of the row. */
    UI_STORE_PICTURES = (GFX_W + UI_GAMES_SMALL_W - 2) / UI_STORE_CARD_STEP + 1 + 2,
};

typedef struct {
    const char *id, *name, *value;
    const gfx_icon_t *icon, *mark;
} ui_store_row_t;

/* The cover of a game for the Store, from tools/apps/cover.py: only the rows above the shelf. */
typedef struct {
    uint16_t palette[16];
    uint8_t dark[16]; /* How far to black, of 256, each colour goes under white letters. */
    uint8_t picture[UI_GAMES_COVER_ROWS * GFX_W / 2];
    uint16_t small[UI_GAMES_SMALL_H * UI_GAMES_SMALL_W];
} ui_store_cover_t;

typedef struct {
    const char *id; /* NULL for the tile that updates all, with the number `updates` on it. */
    const gfx_icon_t *icon;
    const ui_store_cover_t *cover; /* Or NULL. */
} ui_store_place_t;

/* One shelf: the chosen app on its cover, or on a backdrop in the colours of its artwork, and the
 * apps of the shelf in a row under it. Shelves with games are `wide` and show covers, as the Games
 * screen does. */
typedef struct {
    ui_status_t status;
    const char *title, *search;
    const char *position; /* "2 of 8", or NULL. */
    const char *id;       /* NULL for all updates, with the artwork of the first two in `behind`. */
    const char *behind[2];
    const gfx_icon_t *icon;
    const ui_store_cover_t *cover;
    const char *name, *caption, *action, *value;
    int updates;
    /* Place k of the shelf is UI_STORE_TILE_STEP or UI_STORE_CARD_STEP behind the one before it,
     * and `offset` pixels to the left. places[0] is place `first`. The light, or the ring, is at
     * `focus`, which may be between two while it moves. */
    bool wide;
    int offset, first, count;
    float focus;
    ui_store_place_t places[UI_STORE_PLACES];
    int rise, slide; /* How far the row is below its place, and the artwork beside its own. */
    const char *next, *next_count; /* The shelf below, or NULL. */
    bool aside;                    /* The list of shelves is open, so nothing here is chosen. */
} ui_store_shelf_t;

/* What lies under the white layer while a frame is sent. All zeros at first. */
typedef struct {
    gfx_cover_t cover;
    gfx_picture_t pictures[UI_STORE_PICTURES];
    const gfx_backdrop_t *sky; /* The caller's. */
    gfx_round_t sheet;
    const ui_store_cover_t *shaded; /* What `rows` was made for, */
    int16_t shaded_to;              /* and how far to the right. */
    uint8_t rows[UI_GAMES_COVER_ROWS];
} ui_store_layers_t;

/* Whether a caption is shown to its end. */
bool ui_store_caption_fits(const char *caption);
/* The backdrop is layers->sky. */
void ui_store_shelf(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_shelf_t *shelf,
                    ui_store_layers_t *layers);
/* The backdrop of an app, or a calm one for NULL and for an app without artwork. */
const gfx_backdrop_t *ui_store_sky(const char *id);
/* `out` is `part` of the way from one backdrop to the other. */
void ui_store_blend(gfx_backdrop_t *out, const gfx_backdrop_t *from, const gfx_backdrop_t *to,
                    ui_frac_t part);

/* The list of shelves over the one that shows. */
typedef struct {
    struct {
        const char *name, *count;
    } rows[UI_STORE_MENU_ROWS + 1];
    int count, first, selected; /* Rows given, the place of the first, and the chosen place. */
    int shift;                  /* Pixels past the first row. */
    float in;                   /* 0 outside the screen to 1 in its place. */
} ui_store_menu_t;

void ui_store_menu(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_menu_t *menu,
                   ui_store_layers_t *layers);

/* An app of a run of updates. */
typedef enum { UI_STORE_WAITS, UI_STORE_RUNS, UI_STORE_UPDATED } ui_store_turn_t;
typedef struct {
    const char *id;
    const gfx_icon_t *icon;
    ui_store_turn_t turn;
} ui_store_turns_t;

/* All updates, one after the other. */
typedef struct {
    ui_status_t status;
    const char *position, *name, *line, *what, *esc;
    int percent;
    ui_store_turns_t queue[UI_STORE_QUEUE];
    int count;
} ui_store_run_t;

void ui_store_run(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_run_t *run);

/* What came of it. */
typedef struct {
    ui_status_t status;
    const char *title, *line;
    ui_store_turns_t queue[UI_STORE_QUEUE];
    int count;
    float lift;             /* The queue goes up from its place in a run, 0 to 1. */
    const char *buttons[2]; /* The second may be NULL. */
    int selected;
} ui_store_result_t;

void ui_store_result(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_result_t *result,
                     ui_store_layers_t *layers);

typedef struct {
    ui_status_t status;
    const char *title; /* In place of the field for typing, or NULL. */
    const char *search, *position, *empty;
    const ui_store_row_t *rows;
    int count, first, total, selected;
    ui_frac_t scroll; /* Distance past the first row. */
} ui_store_list_t;

void ui_store_list(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_list_t *list);

typedef struct {
    ui_status_t status;
    const gfx_icon_t *icon;
    const char *id, *name, *author, *line;
    const char *summary, *note, *hint; /* Description, warning or completion hint. */
    const char *buttons[2];
    int selected;
} ui_store_app_t;

void ui_store_app(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_app_t *app);

typedef struct {
    ui_status_t status;
    const gfx_icon_t *icon;
    const char *id, *name, *author, *line;
    const char *what, *esc;
    int percent;
} ui_store_progress_t;

void ui_store_progress(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_progress_t *progress);

typedef struct {
    ui_status_t status;
    const char *title, *line, *action;
    const gfx_icon_t *icon;
} ui_store_note_t;

void ui_store_note(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_note_t *note);
