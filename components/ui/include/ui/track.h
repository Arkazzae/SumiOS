/* The choice between SumiOS and another firmware, as two tracks: SumiOS is the main line, the other
 * one the siding, and a train stands on what runs now. */
#pragma once

#include "ui/dialog.h"
#include "ui/status.h"
#include "ui/theme.h"

/* What the tracks show. `amount` counts in UI_TRACK_READ, _COPY and _CUT only. */
typedef enum {
    UI_TRACK_FILE,   /* A siding still to be laid. */
    UI_TRACK_READ,   /* Its sleepers lie as far as `amount`. */
    UI_TRACK_COPY,   /* All sleepers, and the rails as far as `amount`. */
    UI_TRACK_CUT,    /* The same, left behind. */
    UI_TRACK_READY,  /* The switch leads to the siding, the train has not left. */
    UI_TRACK_LEAVE,  /* The train is on the siding. */
    UI_TRACK_ASIDE,  /* So is SumiOS itself, and the main line is free. */
    UI_TRACK_BUSY,   /* Something stands on the siding. */
    UI_TRACK_BACK,   /* It stopped three times. */
    UI_TRACK_GAUGE,  /* Rails of another width. */
    UI_TRACK_LONG,   /* A train longer than the track. */
    UI_TRACK_BROKEN, /* A rail is missing. */
    UI_TRACK_LOCKED,
} ui_track_show_t;

typedef struct {
    uint8_t show; /* A ui_track_show_t. */
    ui_frac_t amount;
    const char *main, *side; /* The plates of the two lines. Either may be NULL. */
    const char *title;
    const char *lines[2];   /* Either may be NULL. With choices only the first is drawn. */
    const char *choices[2]; /* The first is NULL for none. */
    int selected;
} ui_track_t;

void ui_track(gfx_surface_t *s, const ui_track_t *track);

enum { UI_TRACK_ROWS = 4 };

typedef struct {
    const char *name, *value; /* The value may be NULL. */
} ui_track_row_t;

/* The list of what can start. The lines run to the rows, the rails to the selected one. */
typedef struct {
    ui_status_t status;
    const char *title;
    const ui_track_row_t *rows; /* Those that show. */
    int count, selected;
    const char *hint[3]; /* Lines instead of the rows after the first. The first is NULL for none. */
} ui_track_list_t;

void ui_track_list(gfx_surface_t *s, const ui_track_list_t *list);

/* A page of text with a question under it. */
typedef struct {
    const char *title;
    const char *body; /* Wraps to at most three lines. */
    const char *note;
    const char *choices[2];
    int selected;
} ui_track_warning_t;

void ui_track_warning(gfx_surface_t *s, const ui_track_warning_t *warning);

/* A key and what it does, under the bar of ui_boot. */
void ui_boot_key(gfx_surface_t *s, const char *key, const char *does);
