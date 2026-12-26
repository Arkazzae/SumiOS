/* The native Store. App artwork comes from the same atlas as the launcher. */
#pragma once

#include "gfx/path.h"
#include "gfx/stream.h"
#include "ui/status.h"
#include "ui/theme.h"

enum { UI_STORE_ROWS = 3 };

typedef struct {
    const char *id, *name, *value;
    const gfx_icon_t *icon, *mark;
} ui_store_row_t;

typedef struct {
    ui_status_t status;
    const char *title, *search, *position, *empty;
    const ui_store_row_t *rows;
    int count, first, total, selected;
    bool previous, next;
    ui_frac_t scroll; /* Distance past the first row. */
} ui_store_list_t;

void ui_store_list(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_list_t *list);

typedef struct {
    ui_status_t status;
    const gfx_icon_t *icon;
    const char *id, *name, *line;
    const char *summary, *note, *hint; /* Description, warning or completion hint. */
    const char *buttons[2];
    int selected;
} ui_store_app_t;

void ui_store_app(gfx_surface_t *s, gfx_scene_t *scene, const ui_store_app_t *app);

typedef struct {
    ui_status_t status;
    const gfx_icon_t *icon;
    const char *id, *name, *line;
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
