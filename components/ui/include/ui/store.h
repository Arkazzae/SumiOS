/* The screens of the store that are not a list: an app, an install under way, and a message. */
#pragma once

#include "gfx/path.h"
#include "ui/list.h"
#include "ui/status.h"
#include "ui/theme.h"

/* An app: its tile, name and a quieter line, then what Enter does. */
typedef struct {
    ui_status_t status;
    const gfx_icon_t *icon; /* Or NULL for an empty tile. */
    const char *name, *line;
    const char *summary;    /* Or NULL. Two lines at most. */
    const char *note;       /* Or NULL. One line that matters, in place of the summary. */
    const char *hint;       /* Or NULL. One quiet line, in place of the summary. */
    const char *buttons[2]; /* One across the screen, or two side by side. */
    int selected;           /* Of two buttons. */
} ui_store_app_t;

void ui_store_app(gfx_surface_t *s, const ui_store_app_t *app);

/* An app as it downloads and installs. */
typedef struct {
    ui_status_t status;
    const gfx_icon_t *icon;
    const char *name, *line;
    const char *what; /* Such as "Downloading 12 of 23 KB". */
    const char *esc;  /* What Esc does, or NULL. */
    int percent;      /* 0 to 100. */
} ui_store_progress_t;

void ui_store_progress(gfx_surface_t *s, const ui_store_progress_t *progress);

/* The title and a line under it, or with `row` a list of that row alone below a line that
 * matters, or with `empty` a quiet line where the first row of a list would be. */
typedef struct {
    ui_status_t status;
    const char *title, *line;
    const ui_row_t *row; /* Or NULL. */
    bool empty;
} ui_store_note_t;

void ui_store_note(gfx_surface_t *s, const ui_store_note_t *note);
