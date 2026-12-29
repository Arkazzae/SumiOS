/* For the screens an app shows before it has anything to show: no files yet, no card, no network.
 *
 * Each app draws its own scene, in the places and colours its screens have when they are full. Here
 * is only what more than one of them needs. */
#pragma once
#include "ui.h"

/* What takes less than this is not worth a word on the screen. A screen that appears for a moment
 * and goes looks like an error. */
enum { UNSAID = 400000 };

static inline void faint(gfx_surface_t *s, double x, double y, double w, double h, double r,
                         unsigned c, uint8_t alpha)
{
    gfx_round_t b = {FX(x), FX(y), FX(w), FX(h), FX(r)};
    gfx_round(s, &b, (gfx_ink_t){rgb(c), alpha});
}

/* A microSD card `h` high, its contacts at the top. It is 0.73 of that wide. */
static inline void sd_card(gfx_surface_t *s, double x, double y, double h, unsigned body,
                           unsigned contacts)
{
    static const uint8_t outline[][2] = {{6, 0},     {74, 0},  {80, 6},  {80, 26},  {87, 33},
                                         {87, 44},   {82, 49}, {82, 54}, {110, 82}, {110, 144},
                                         {104, 150}, {6, 150}, {0, 144}, {0, 6}};
    enum { POINTS = sizeof outline / sizeof *outline };
    gfx_point_t p[POINTS];
    double u = h / 150;
    for (int i = 0; i < POINTS; i++)
        p[i] = (gfx_point_t){FX(x + outline[i][0] * u), FX(y + outline[i][1] * u)};
    gfx_polygon(s, p, POINTS, ink(body));
    for (int i = 0; i < 6; i++)
        box(s, x + (9 + 11.5 * i) * u, y + 9 * u, 7 * u, 27 * u, 1.5 * u, contacts);
}

/* At most `rows` lines in `room` pixels, broken between words. Returns the baseline of the last. */
static inline int wrapped(gfx_surface_t *s, int x, int y, const char *t, os_font_t font,
                          unsigned col, int room, int rows, int leading)
{
    for (; rows > 1; rows--, y += leading) {
        size_t n = line_bytes(t, font, room);
        if (!t[n])
            break;
        gfx_text(s, x, y, t, n, &(gfx_style_t){os_font(font), GFX_LEFT, 0, ink(col)});
        t = line_next(t, n);
    }
    fit(x, y, t, font, col, room);
    return y;
}
