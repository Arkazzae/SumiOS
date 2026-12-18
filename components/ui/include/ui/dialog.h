/* A question in the middle of the screen, with one or two choices.
 *
 * Over an app, the scene darkens the app with `dim` = UI_DIM and cuts out the sheet with
 * `sheet` = ui_dialog_sheet(), so the app's pixels are never touched. Over a system screen there is
 * only the white layer: draw the screen, cover it with
 * gfx_rect(s, 0, 0, GFX_W, GFX_H, (gfx_ink_t){UI_BACKGROUND, UI_DIM_ALPHA}), then the dialog. */
#pragma once

#include "gfx/surface.h"

enum { UI_DIM = 46, UI_DIM_ALPHA = 184 }; /* Both leave 28% of the brightness. */

typedef struct {
    const char *title; /* One line. A long title makes the sheet wider. */
    const char *body;  /* Wraps to at most three lines. */
    const char *choices[2]; /* The second may be NULL. */
    int selected; /* 0 or 1. */
    bool twice; /* The second choice wipes much at once: it acts on the second Enter only. */
} ui_dialog_t;

gfx_round_t ui_dialog_sheet(const ui_dialog_t *dialog);

/* The grey sheet and its content. */
void ui_dialog(gfx_surface_t *s, const ui_dialog_t *dialog);
