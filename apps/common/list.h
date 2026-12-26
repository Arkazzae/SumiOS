/* System-style lists on the full-colour app surface. */
#pragma once
#include "ui.h"

enum { Paper = 0x000000, Card = 0x222222, Dim = 0xbbbbbb, OnWhite = 0x555555 };

/* The focused row grows into the gaps without moving the text. */
static inline void list_card(gfx_surface_t *s, int y, int height, bool focus)
{
    if (focus)
        box(s, 4, y - 1, 232, height + 2, 9, WHITE);
    else
        box(s, 8, y, 224, height, 9, Card);
}
