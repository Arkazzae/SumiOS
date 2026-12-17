/* What the parts of home share. */
#pragma once

#include "ui/home.h"

/* The hour as shown, from 1 to 12 in the twelve hour form. */
static inline unsigned ui_hour(unsigned hour, bool twelve)
{
    return twelve ? (hour + 11) % 12 + 1 : hour;
}

/* HH:MM, or H:MM before ten without `two`, as on a 12-hour clock. `out` has room for 6. */
static inline char *ui_clock(char *out, unsigned hour, unsigned minute, bool two)
{
    char *p = out;
    if (hour >= 10 || two)
        *p++ = (char)('0' + hour / 10);
    *p++ = (char)('0' + hour % 10);
    *p++ = ':';
    *p++ = (char)('0' + minute / 10);
    *p++ = (char)('0' + minute % 10);
    *p = 0;
    return out;
}

/* The quiet looks, in face.c and hands.c. */
void home_quiet(gfx_surface_t *s, const ui_home_t *home);
void home_hands(gfx_surface_t *s, const ui_home_t *home, const ui_face_t *face);

/* A notice in a narrow column: up to two lines broken between words, the last one at `y`. */
void home_notice(gfx_surface_t *s, int x, int y, int width, const char *text, gfx_align_t align);

/* The controls beside a card, in controls.c. `width` is the room left of the card. */
void home_controls(gfx_surface_t *s, const ui_controls_t *c, const ui_card_t *card, int width);

/* Three keys around the middle one at `cx`, `cy`: `gap` apart, `r` the radius of the middle,
 * `size` of the icons. */
void home_keys(gfx_surface_t *s, const ui_controls_t *c, int cx, int cy, int gap, int r, int size);

/* A progress bar from x = 12, unless `progress` is negative. */
void home_bar(gfx_surface_t *s, int y, int width, ui_frac_t progress);
