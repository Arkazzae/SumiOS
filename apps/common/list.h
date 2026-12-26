/* System-style lists on the full-colour app surface. */
#pragma once
#include "service.h"

enum { Paper = 0x000000, Card = 0x222222, Dim = 0xbbbbbb, OnWhite = 0x555555 };

/* The focused row grows into the gaps without moving the text. */
static inline void list_card(gfx_surface_t *s, int y, int height, bool focus)
{
    if (focus)
        box(s, 4, y - 1, 232, height + 2, 9, WHITE);
    else
        box(s, 8, y, 224, height, 9, Card);
}

static inline void list_status(gfx_surface_t *s, const char *name, int status)
{
    L(12, 23, name, Title, WHITE);
    C(120, 74, status ? reason(status) : T(EMPTY), Medium, WHITE);
    if (status != OS_PENDING) {
        const char *again = T(AGAIN);
        int w = width(again, SmallB) + 32;
        box(s, (240 - w) / 2, 95, w, 26, 9, Card);
        C(120, 113, again, SmallB, Dim);
    }
}
