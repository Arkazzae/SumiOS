/* The memory card between two halves, the device and a computer. The white half has the card. */
#pragma once

#include "ui/theme.h"

typedef struct {
    const char *names[2]; /* Of the halves. */
    ui_frac_t side;       /* 0 for the card in the left half, UI_ONE in the right one. */
    const char *title;
    const char *lines[2]; /* Under it. Either may be NULL, the second only with room for both. */
} ui_drive_t;

void ui_drive(gfx_surface_t *s, const ui_drive_t *drive);
