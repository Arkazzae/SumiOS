/* The update page of settings, and the screen while an update is written. */
#pragma once

#include "gfx/path.h"
#include "ui/status.h"
#include "ui/theme.h"

/* The version, what it brings or what happened, and the one thing Enter does. */
typedef struct {
    ui_status_t status;
    const char *title;
    const char *lines[2]; /* Or NULL. A first line alone breaks into two where it has to. */
    const char *note;     /* A quieter line under them, or NULL. */
    bool alert;           /* The note is white, as for a version that did not start. */
    const gfx_icon_t *icon;
    const char *button; /* NULL while there is nothing to do. */
} ui_update_t;

void ui_update(gfx_surface_t *s, const ui_update_t *update);

/* A large percentage over a bar. */
typedef struct {
    const char *title;
    int percent; /* 0 to 100. */
    const char *lines[2];
} ui_progress_t;

void ui_progress(gfx_surface_t *s, const ui_progress_t *progress);
