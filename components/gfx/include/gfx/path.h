/* Outlines: lines, arcs, polygons and icons at any size. Drawing one takes up to 4.9 KB of stack. */
#pragma once

#include "gfx/surface.h"

typedef struct {
    gfx_fx_t x, y;
} gfx_point_t;

/* An icon is an outline in a square of 256 units, one byte per coordinate.
 *
 * Each command is one byte, the operation in the top two bits and a count in the low six, then
 * `count` groups of coordinates:
 *   0  end of the icon, count is 0
 *   1  start a contour at x y (count is 1); the previous one closes by itself
 *   2  lines to x y
 *   3  quadratic curves, control point and end: cx cy x y
 * Winding is non-zero, as in SVG. Where contours overlap, pixels on their edges can come out too
 * bright.
 *
 * Icons larger than 4096 px are not drawn. Radii and widths above 4096 px count as 4096 px. */
typedef struct {
    const uint8_t *data;
} gfx_icon_t;

enum { GFX_PATH_END, GFX_PATH_MOVE, GFX_PATH_LINE, GFX_PATH_QUAD };

/* The sine of an angle in 1/65536 of a turn, in 1/32768, from the table that draws arcs. */
int32_t gfx_sine(uint32_t angle);

/* Centre and size of the whole 256-unit square. */
void gfx_icon(gfx_surface_t *s, const gfx_icon_t *icon, gfx_fx_t cx, gfx_fx_t cy, gfx_fx_t size, gfx_ink_t ink);

void gfx_polygon(gfx_surface_t *s, const gfx_point_t *p, int n, gfx_ink_t ink);

/* Lines joined and ended with round caps. */
void gfx_polyline(gfx_surface_t *s, const gfx_point_t *p, int n, gfx_fx_t width, gfx_ink_t ink);

void gfx_circle(gfx_surface_t *s, gfx_fx_t cx, gfx_fx_t cy, gfx_fx_t r, gfx_ink_t ink);

/* Part of a ring with round ends. `r` runs through the middle of the stroke. Angles are in 1/65536 of a
 * turn, clockwise from twelve o'clock. A sweep of 65536 draws the whole ring without ends. */
void gfx_arc(gfx_surface_t *s, gfx_fx_t cx, gfx_fx_t cy, gfx_fx_t r, gfx_fx_t width, int32_t start, int32_t sweep,
             gfx_ink_t ink);
