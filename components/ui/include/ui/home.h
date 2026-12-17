/* Home: the time, and whatever is going on right now. */
#pragma once

#include "gfx/stream.h"
#include "ui/status.h"
#include "ui/theme.h"

/* Something running: music, a timer, a weather warning. */
typedef struct {
    gfx_image_t picture;             /* 96 x 96. */
    const gfx_backdrop_t *backdrop; /* Colours from the picture, or NULL for black. */
    const char *title, *line;
    ui_frac_t progress; /* 0 to UI_ONE, negative for no bar. */
} ui_card_t;

typedef struct {
    ui_status_t status; /* `left` is the short date, shown only next to a card. */
    const char *time, *date; /* Without a time, quiet home shows the name of the system. */
    const char *notice;    /* One line under the clock, such as a low battery, or NULL. */
    const ui_card_t *card; /* NULL when nothing is running. */
    const ui_card_t *next; /* Shows at the right edge when several things run, or NULL. */
    /* From 0, quiet, to UI_ONE, the clock beside the card. Only the two ends are drawn so far:
     * values in between show the nearer one. */
    ui_frac_t live;
} ui_home_t;

/* The white layer. The notice shows only on quiet home; next to a card the battery says it. */
void ui_home(gfx_surface_t *s, const ui_home_t *home);

/* Sets the backdrop and the pictures of the scene. `pictures` has room for two. */
void ui_home_scene(const ui_home_t *home, gfx_picture_t *pictures, gfx_scene_t *scene);
