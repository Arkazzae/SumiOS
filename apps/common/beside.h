/* The words of a screen that has nothing to show yet, on the left. The scene stands beside them. */
#pragma once
#include "scene.h"

/* Room for the words from x = 12. A scene starts at 150, a card at 168. */
enum { BESIDE = 132, BESIDE_CARD = 148 };

static inline int lines(const char *t, os_font_t font, int room)
{
    int n = 1;
    for (size_t k; k = line_bytes(t, font, room), t[k]; n++)
        t = line_next(t, k);
    return n;
}

/* What is the case, then what to do about it, two lines each at most and centred on `mid`. Returns
 * the last baseline. */
static inline int beside(gfx_surface_t *s, int mid, int room, const char *title, const char *hint,
                         unsigned fg, unsigned soft)
{
    int rows = lines(title, Medium, room) > 1 ? 2 : 1, more = 0;
    if (hint)
        more = lines(hint, Small, room) > 1 ? 37 : 20;
    int y =
        wrapped(s, 12, mid + 6 - ((rows - 1) * 20 + more) / 2, title, Medium, fg, room, rows, 20);
    return hint ? wrapped(s, 12, y + 20, hint, Small, soft, room, 2, 17) : y;
}
