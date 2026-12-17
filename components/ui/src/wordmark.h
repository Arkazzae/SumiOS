/* The wordmark as outlines, one per letter. Type at this size would need a font of its own. */
#pragma once

#include "gfx/path.h"

enum { UI_WORDMARK_LETTERS = 6 };

typedef struct {
    gfx_icon_t outline;
    int16_t x; /* Centre of the letter's square from the middle of the screen, in 1/256 px. */
} ui_letter_t;

extern const ui_letter_t ui_wordmark[UI_WORDMARK_LETTERS];
extern const gfx_fx_t ui_wordmark_y, ui_wordmark_size; /* Centre and size of every square. */

/* In white, where the boot screen has it. In boot.c. */
void wordmark(gfx_surface_t *s);
