/* The list of notifications, and its empty screen. */
#pragma once

#include "gfx/path.h"
#include "gfx/stream.h"
#include "ui/status.h"
#include "ui/theme.h"

enum { UI_NOTICES_ROWS = 3 }; /* That fit. */

typedef struct {
    const char *id;         /* Of the app, for its artwork, or NULL. */
    const gfx_icon_t *icon; /* Without artwork. */
    const char *title;
    const char *line; /* Or NULL. */
    const char *when; /* Or NULL. */
    bool fresh;       /* Its title is heavier. */
    bool action;      /* A row that is no notification: only its title shows. */
} ui_notice_t;

typedef struct {
    ui_status_t status;
    const char *title;
    const ui_notice_t *rows; /* From `first` on, as many as show. */
    int count, first, total, selected;
    ui_frac_t scroll; /* Distance past the first row. */
} ui_notices_t;

void ui_notices(gfx_surface_t *s, gfx_scene_t *scene, const ui_notices_t *list);

void ui_notices_empty(gfx_surface_t *s, const ui_status_t *status, const char *title,
                      const char *says, const char *line);
