/* A list with a title, such as settings. */
#pragma once

#include "gfx/path.h"
#include "ui/status.h"
#include "ui/theme.h"

typedef enum { UI_NO_SWITCH, UI_SWITCH_OFF, UI_SWITCH_ON } ui_switch_t;

typedef struct {
    const gfx_icon_t *icon; /* Or NULL. */
    const char *label;
    const char *value; /* Or NULL. Not drawn next to a switch. */
    ui_switch_t toggle;
} ui_row_t;

typedef struct {
    ui_status_t status;
    const char *title;
    const ui_row_t *rows;
    int count;
    int selected;
    ui_frac_t scroll; /* Rows moved up under the title, in UI_ONE per row. */
} ui_list_t;

void ui_list(gfx_surface_t *s, const ui_list_t *list);
