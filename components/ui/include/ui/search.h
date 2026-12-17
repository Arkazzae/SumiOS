/* Search: the typed text and what it found. */
#pragma once

#include "gfx/path.h"

typedef struct {
    const gfx_icon_t *icon;
    const char *label;
    const char *kind; /* App, setting, note. */
} ui_result_t;

typedef struct {
    const char *typed;
    const char *completion; /* Shown after the cursor, or NULL. */
    const char *message;    /* A line above the results, such as no results, or NULL. */
    const ui_result_t *results; /* As many as fit: three, or two under a message. */
    int count;
    int selected;
} ui_search_t;

void ui_search(gfx_surface_t *s, const ui_search_t *search);
