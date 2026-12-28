/* For a scene that stands on the right with its words on the left. */
#pragma once
#include "scene.h"

/* What is the case, and under it what to do, two lines each at most. `y` is the first baseline. */
static inline void beside(gfx_surface_t *s, int x, int y, int room, const char *title,
                          const char *hint, unsigned fg, unsigned soft)
{
    y = wrapped(s, x, y, title, Medium, fg, room, 2, 19);
    wrapped(s, x, y + 21, hint, Small, soft, room, 2, 17);
}

/* A shape with round corners: the polygon and a line `w` wide around it, half of it outside. */
static inline void soft_shape(gfx_surface_t *s, const double (*at)[2], int n, double w, unsigned c)
{
    gfx_point_t p[9];
    for (int i = 0; i < n; i++)
        p[i] = (gfx_point_t){FX(at[i][0]), FX(at[i][1])};
    p[n] = p[0];
    gfx_polygon(s, p, n, ink(c));
    gfx_polyline(s, p, n + 1, FX(w), ink(c));
}

/* A crack from the left to the right, `h` is the height of the card or folder it goes through. */
static inline void crack(gfx_surface_t *s, double x, double y, double w, double h, unsigned ground)
{
    static const uint8_t at[][2] = {{0, 72}, {26, 61}, {42, 77}, {66, 59}, {100, 74}};
    gfx_point_t p[5];
    for (int i = 0; i < 5; i++)
        p[i] = (gfx_point_t){FX(x + at[i][0] * w / 100), FX(y + at[i][1] * h / 100)};
    p[0].x -= FX(3);
    p[4].x += FX(3);
    gfx_polyline(s, p, 5, FX(h / 22), ink(ground));
}

/* A card that is there and cannot be read. */
static inline void cracked_card(gfx_surface_t *s, double x, double y, double h, unsigned body,
                                unsigned contacts, unsigned ground)
{
    sd_card(s, x, y, h, body, contacts);
    crack(s, x, y, h * 0.73, h, ground);
}
