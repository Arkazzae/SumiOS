/* What runs in the background, on a dark sheet over an app. It slides in from the top. */
#pragma once

#include "gfx/stream.h"
#include "ui/controls.h"

typedef struct {
    gfx_image_t picture; /* 34 x 34, from ui_thumb. */
    bool marked;         /* The card has a sign on its picture, so the picture dims. */
    const char *title, *line;
    const ui_controls_t *controls; /* Or NULL. A list to tick is not shown here. */
    ui_frac_t shown; /* From 0, above the screen, to UI_ONE, in place, over UI_STRIP_MS. */
} ui_strip_t;

enum { UI_STRIP_MS = 200 };

/* On the white layer. */
void ui_strip(gfx_surface_t *s, const ui_strip_t *strip);

/* The sheet and the picture on it, kept in `sheet` and `picture`. The rest of the scene is the
 * app's. */
void ui_strip_scene(const ui_strip_t *strip, gfx_round_t *sheet, gfx_picture_t *picture,
                    gfx_scene_t *scene);
