/* What the keys do to a card, beside it on home and in the strip over an app. The title and the
 * line come from the card. */
#pragma once

#include "gfx/path.h"
#include "ui/theme.h"

typedef enum {
    UI_CONTROL_KEYS,   /* Three things under left, Enter and right. */
    UI_CONTROL_BUTTON, /* One button, such as Dismiss. */
    UI_CONTROL_STOP,  /* One button that stops. The strip has no room for its text and shows a sign.
                       */
    UI_CONTROL_TICKS, /* A short list to tick, on home only. */
} ui_control_t;

/* A key beside the middle one: an icon, or a short text such as +1. */
typedef struct {
    const gfx_icon_t *icon;
    const char *text;
} ui_side_t;

typedef struct {
    const char *label;
    bool done;
} ui_tick_t;

typedef struct {
    ui_control_t kind;

    /* UI_CONTROL_KEYS. The middle key shows pause while `playing`, play otherwise. */
    ui_side_t sides[2];
    bool playing;
    int8_t pressed;      /* -1 when the left key was just pressed, 1 the right one, else 0. */
    ui_frac_t progress;  /* A bar under the keys, or negative for none. */
    const char *caption; /* Under the keys when there is no bar, such as 1 of 5, or NULL. */

    const char *button; /* UI_CONTROL_BUTTON and UI_CONTROL_STOP. */

    /* UI_CONTROL_TICKS: as many as there are, four show at a time. */
    const ui_tick_t *ticks;
    int count, selected;
} ui_controls_t;
