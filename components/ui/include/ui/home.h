/* Home: the time, and whatever is going on right now. */
#pragma once

#include "gfx/stream.h"
#include "ui/controls.h"
#include "ui/face.h"
#include "ui/status.h"
#include "ui/theme.h"

/* Something running: music, a timer, a weather warning. */
typedef struct {
    gfx_image_t picture;            /* 96 x 96. */
    const gfx_backdrop_t *backdrop; /* Colours from the picture, or NULL for black. */
    const char *title, *line;
    ui_frac_t progress;     /* 0 to UI_ONE, negative for no bar. */
    bool paused;            /* The background dims. */
    const gfx_icon_t *mark; /* A sign on the picture, which dims under it: play or Wi-Fi. */
} ui_card_t;

typedef struct {
    ui_status_t status;      /* `left` is the short date, shown next to a card and in Cities. */
    const char *time, *date; /* Without a time, quiet home shows the name of the system. */
    /* A line on quiet home, such as a low battery, or NULL. face.h says where it goes. Next to
     * a card the battery says it. */
    const char *notice;
    const ui_card_t *card; /* NULL when nothing is running. */
    const ui_card_t *next; /* Shows at the right edge when several things run, or NULL. */
    /* From 0, quiet, to UI_ONE, the clock beside the card. Only the two ends are drawn so far:
     * values in between show the nearer one. */
    ui_frac_t live;
    const ui_face_t *face;         /* The look of quiet home, or NULL for the classic one. */
    const ui_controls_t *controls; /* Beside the card instead of the clock, or NULL. */
    /* While cards switch: the card that goes, and the time from 0 to UI_ONE over
     * UI_SWITCH_MS. The card that comes slides in over it from the right, or with `back` the
     * card that goes slides away to the right over the one that comes. */
    const ui_card_t *from;
    ui_frac_t switched;
    bool back;
} ui_home_t;

enum { UI_SWITCH_MS = 260 };

/* What ui_home_scene fills in: at most three pictures, two of them on any column, and the
 * background. */
typedef struct {
    gfx_picture_t pictures[3];
    gfx_backdrop_t backdrop;
} ui_home_layers_t;

/* The white layer. */
void ui_home(gfx_surface_t *s, const ui_home_t *home);

/* Sets the background and the pictures of the scene, kept in `layers`. */
void ui_home_scene(const ui_home_t *home, ui_home_layers_t *layers, gfx_scene_t *scene);
