/* Drawing into the canvas: dots, lines, spray, fill, shapes and stamps. Every edge is hard,
 * because a pixel holds one of sixteen colours. */
#include <stdlib.h>
#include <string.h>

#include "paint.h"

enum { SEEDS = 192, STAMP_HALF = 16 /* Half the side of a stamp. */ };

/* Sizes of each tool: the side of a pencil, the radius of the others, in pixels. */
const uint8_t sizes[TOOLS][4] = {{1, 2, 3, 5}, {2, 4, 6, 9}, {6, 10, 14, 20}, {0}, {0}, {0}};
/* How many kinds there are of the tools that have kinds. */
const uint8_t kinds[TOOLS] = {0, 0, 0, 0, 3, 4};

/* Stamps are 32 x 32 px, drawn from circles and polygons in half pixels around their middle. */
static const int8_t star_points[10][2] = {{0, -29}, {8, -8},   {30, -7}, {12, 7},   {19, 29},
                                          {0, 16},  {-19, 29}, {-12, 7}, {-30, -7}, {-8, -8}};
static const int8_t heart_point[3][2] = {{-31, -4}, {31, -4}, {0, 30}};
static const int8_t petals[5][2] = {{0, -18}, {17, -6}, {11, 15}, {-11, 15}, {-17, -6}};

/* Where a pen puts its pixels: into the canvas, or onto the screen for a preview. */
typedef struct {
    uint8_t *canvas;
    gfx_surface_t *screen;
    uint8_t colour;
    uint16_t ink;
    bool square;
    int size; /* Side of a square, radius of a disc. */
} pen_t;

uint8_t *canvas(paint_t *p)
{
    return p->canvas[p->now_on];
}

static uint8_t *spare(paint_t *p)
{
    return p->canvas[!p->now_on];
}

int pixel(const uint8_t *c, int x, int y)
{
    uint8_t b = c[y * ROW + x / 2];
    return x & 1 ? b & 15 : b >> 4;
}

static void set(uint8_t *c, int x, int y, int colour)
{
    uint8_t *b = &c[y * ROW + x / 2];
    *b = (uint8_t)(x & 1 ? (*b & 0xF0) | colour : (*b & 0x0F) | colour << 4);
}

void box_add(box_t *b, int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > GFX_W ? GFX_W : x1;
    y1 = y1 > GFX_H ? GFX_H : y1;
    if (x0 >= x1 || y0 >= y1)
        return;
    if (b->x0 >= b->x1) {
        *b = (box_t){(int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1};
        return;
    }
    b->x0 = (int16_t)(x0 < b->x0 ? x0 : b->x0);
    b->y0 = (int16_t)(y0 < b->y0 ? y0 : b->y0);
    b->x1 = (int16_t)(x1 > b->x1 ? x1 : b->x1);
    b->y1 = (int16_t)(y1 > b->y1 ? y1 : b->y1);
}

void box_join(box_t *b, const box_t *other)
{
    box_add(b, other->x0, other->y0, other->x1, other->y1);
}

/* Pixels x0 .. x1 of row y. On the screen the clip counts, and the hidden last row follows the one
 * above it. */
static void run(const pen_t *pen, int y, int x0, int x1)
{
    if (!pen->screen) {
        x0 = x0 < 0 ? 0 : x0;
        x1 = x1 > GFX_W ? GFX_W : x1;
        for (int x = x0; y >= 0 && y < GFX_H && x < x1; x++)
            set(pen->canvas, x, y, pen->colour);
        return;
    }
    gfx_surface_t *s = pen->screen;
    const gfx_rect_t *c = &s->clip;
    x0 = x0 < c->x ? c->x : x0;
    x1 = x1 > c->x + c->w ? c->x + c->w : x1;
    if (y < c->y || y >= c->y + c->h || y >= GFX_H || x0 >= x1)
        return;
    for (int row = y; row == y || (row == GFX_H && y == GFX_H - 1); row++) {
        uint16_t *line = (uint16_t *)((uint8_t *)s->pixels + row * s->stride);
        for (int x = x0; x < x1; x++)
            line[x] = pen->ink;
    }
    s->dirty_x0 = (int16_t)(x0 < s->dirty_x0 ? x0 : s->dirty_x0);
    s->dirty_x1 = (int16_t)(x1 > s->dirty_x1 ? x1 : s->dirty_x1);
}

static int root(int v)
{
    int r = 0;
    while ((r + 1) * (r + 1) <= v)
        r++;
    return r;
}

/* A square of `size` pixels, or the pixels whose centres are within `size` of the corner x, y. */
static void pen_dot(const pen_t *pen, int x, int y)
{
    int r = pen->size;
    if (pen->square) {
        for (int row = y - r / 2; row < y - r / 2 + r; row++)
            run(pen, row, x - r / 2, x - r / 2 + r);
        return;
    }
    for (int row = y - r; row < y + r; row++) {
        int d = 2 * (row - y) + 1, odd = root(4 * r * r - d * d);
        odd -= !(odd & 1);
        if (odd > 0)
            run(pen, row, x - (odd + 1) / 2, x + (odd + 1) / 2);
    }
}

static void pen_line(const pen_t *pen, int x0, int y0, int x1, int y1)
{
    int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    for (int error = dx + dy;;) {
        pen_dot(pen, x0, y0);
        if (x0 == x1 && y0 == y1)
            return;
        int twice = 2 * error;
        if (twice >= dy) {
            error += dy;
            x0 += sx;
        }
        if (twice <= dx) {
            error += dx;
            y0 += sy;
        }
    }
}

static pen_t tool_pen(paint_t *p)
{
    pen_t pen = {
        canvas(p), NULL, p->colour, 0, p->tool == PENCIL, sizes[p->tool][p->size[p->tool]]};
    if (p->tool == SHAPE)
        pen.size = 1;
    return pen;
}

int brush_radius(const paint_t *p)
{
    int size = sizes[p->tool][p->size[p->tool]];
    switch (p->tool) {
    case PENCIL:
        return size * 128;
    case BRUSH:
    case SPRAY:
        return size * 256;
    case SHAPE:
        return 256;
    case STAMP:
        return STAMP_HALF * 256;
    }
    return 0;
}

static box_t around(const paint_t *p, int x0, int y0, int x1, int y1)
{
    int reach = brush_radius(p) / 256 + 1;
    box_t b = {0};
    box_add(&b, (x0 < x1 ? x0 : x1) - reach, (y0 < y1 ? y0 : y1) - reach,
            (x0 > x1 ? x0 : x1) + reach, (y0 > y1 ? y0 : y1) + reach);
    return b;
}

box_t dot(paint_t *p, int x, int y)
{
    pen_t pen = tool_pen(p);
    pen_dot(&pen, x, y);
    return around(p, x, y, x, y);
}

box_t stroke(paint_t *p, int x0, int y0, int x1, int y1)
{
    pen_t pen = tool_pen(p);
    pen_line(&pen, x0, y0, x1, y1);
    return around(p, x0, y0, x1, y1);
}

box_t spray(paint_t *p, int x, int y, unsigned dots)
{
    int r = sizes[SPRAY][p->size[SPRAY]];
    uint8_t *c = canvas(p);
    for (unsigned i = 0; i < dots; i++) {
        /* A few tries for a point inside the circle; a dot that finds none is skipped. */
        for (int tries = 0; tries < 4; tries++) {
            int dx = (int)(os_random() % (unsigned)(2 * r)) - r;
            int dy = (int)(os_random() % (unsigned)(2 * r)) - r;
            int px = x + dx, py = y + dy;
            if ((2 * dx + 1) * (2 * dx + 1) + (2 * dy + 1) * (2 * dy + 1) > 4 * r * r)
                continue;
            if (px >= 0 && px < GFX_W && py >= 0 && py < GFX_H)
                set(c, px, py, p->colour);
            break;
        }
    }
    return around(p, x, y, x, y);
}

/* --- Fill --- */

typedef struct {
    uint8_t *c;
    const uint8_t *before;
    int target, colour, count;
    bool lost; /* A seed did not fit on the stack. */
    uint8_t seeds[SEEDS][2];
} fill_t;

static void push(fill_t *f, int x, int y)
{
    if (f->count == SEEDS) {
        f->lost = true;
        return;
    }
    f->seeds[f->count][0] = (uint8_t)x;
    f->seeds[f->count][1] = (uint8_t)y;
    f->count++;
}

/* Seeds the runs of the target colour in row y between x0 and x1. */
static void seed_row(fill_t *f, int y, int x0, int x1)
{
    if (y < 0 || y >= GFX_H)
        return;
    for (int x = x0; x <= x1; x++)
        if (pixel(f->c, x, y) == f->target && (x == x0 || pixel(f->c, x - 1, y) != f->target))
            push(f, x, y);
}

static bool filled(const fill_t *f, int x, int y)
{
    return x >= 0 && x < GFX_W && y >= 0 && y < GFX_H && pixel(f->c, x, y) == f->colour &&
           pixel(f->before, x, y) == f->target;
}

/* After the stack overflowed: every pixel of the target colour next to a filled one is a seed. The
 * copy from before the fill tells which pixels this fill painted. */
static void seed_again(fill_t *f)
{
    f->lost = false;
    for (int y = 0; y < GFX_H; y++)
        for (int x = 0; x < GFX_W; x++)
            if (pixel(f->c, x, y) == f->target && (filled(f, x - 1, y) || filled(f, x + 1, y) ||
                                                   filled(f, x, y - 1) || filled(f, x, y + 1)))
                push(f, x, y);
}

/* Scanline fill in fixed memory. Needs the undo copy made just before. */
box_t bucket(paint_t *p, int x, int y)
{
    fill_t f = {canvas(p), spare(p), 0, p->colour, 0, false, {{0}}};
    box_t changed = {0};
    x = x < GFX_W ? x : GFX_W - 1;
    y = y < GFX_H ? y : GFX_H - 1;
    f.target = pixel(f.c, x, y);
    if (f.target == f.colour)
        return changed;
    push(&f, x, y);
    while (f.count || f.lost) {
        if (!f.count) {
            seed_again(&f);
            continue;
        }
        f.count--;
        int sx = f.seeds[f.count][0], sy = f.seeds[f.count][1], left = sx, right = sx;
        if (pixel(f.c, sx, sy) != f.target)
            continue;
        while (left > 0 && pixel(f.c, left - 1, sy) == f.target)
            left--;
        while (right < GFX_W - 1 && pixel(f.c, right + 1, sy) == f.target)
            right++;
        for (int i = left; i <= right; i++)
            set(f.c, i, sy, f.colour);
        box_add(&changed, left, sy, right + 1, sy + 1);
        seed_row(&f, sy - 1, left, right);
        seed_row(&f, sy + 1, left, right);
    }
    return changed;
}

/* --- Shapes and stamps --- */

/* An outline 2 px wide inside the box from corner to corner, tested at the centre of each pixel
 * with doubled coordinates so that everything stays whole. */
static void ellipse(const pen_t *pen, int x0, int y0, int x1, int y1)
{
    int64_t a = x1 - x0, b = y1 - y0, ia = a - 4, ib = b - 4;
    for (int y = y0; y < y1; y++) {
        int64_t dy = 2 * y + 1 - (y0 + y1);
        int start = -1;
        for (int x = x0; x <= x1; x++) {
            int64_t dx = 2 * x + 1 - (x0 + x1);
            bool in =
                x < x1 && dx * dx * b * b + dy * dy * a * a <= a * a * b * b &&
                (ia <= 0 || ib <= 0 || dx * dx * ib * ib + dy * dy * ia * ia > ia * ia * ib * ib);
            if (in && start < 0)
                start = x;
            if (!in && start >= 0) {
                run(pen, y, start, x);
                start = -1;
            }
        }
    }
}

box_t shape(paint_t *p, gfx_surface_t *screen, int x0, int y0, int x1, int y1)
{
    pen_t pen = tool_pen(p);
    uint32_t rgb = palette[p->colour];
    if (screen) {
        pen.screen = screen;
        pen.ink = gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
    }
    int kind = p->size[SHAPE];
    if (kind == LINE || x0 == x1 || y0 == y1) {
        pen_line(&pen, x0, y0, x1, y1);
    } else if (kind == RECTANGLE) {
        pen_line(&pen, x0, y0, x1, y0);
        pen_line(&pen, x1, y0, x1, y1);
        pen_line(&pen, x1, y1, x0, y1);
        pen_line(&pen, x0, y1, x0, y0);
    } else {
        ellipse(&pen, x0 < x1 ? x0 : x1, y0 < y1 ? y0 : y1, x0 > x1 ? x0 : x1, y0 > y1 ? y0 : y1);
    }
    return around(p, x0, y0, x1, y1);
}

static bool in_circle(int x, int y, int cx, int cy, int r)
{
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r;
}

/* Even and odd crossings of a ray to the right. */
static bool in_polygon(int x, int y, const int8_t (*points)[2], int n)
{
    bool in = false;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        int xi = points[i][0], yi = points[i][1], xj = points[j][0], yj = points[j][1];
        if ((yi > y) == (yj > y))
            continue;
        int side = (x - xi) * (yj - yi) - (xj - xi) * (y - yi);
        in ^= yj > yi ? side < 0 : side > 0;
    }
    return in;
}

/* Whether the point x, y, in half pixels from the middle, belongs to a stamp. */
bool stamp_covers(int kind, int x, int y)
{
    int d = x * x + y * y;
    switch (kind) {
    case HEART:
        return in_circle(x, y, -15, -10, 17) || in_circle(x, y, 15, -10, 17) ||
               in_polygon(x, y, heart_point, 3);
    case STAR:
        return in_polygon(x, y, star_points, 10);
    case FLOWER:
        if (d <= 7 * 7)
            return false;
        for (int i = 0; i < 5; i++)
            if (in_circle(x, y, petals[i][0], petals[i][1], 13))
                return true;
        return false;
    }
    /* The face is a ring 2 px wide, the mouth the lower part of another. */
    int mouth = x * x + (y - 2) * (y - 2);
    return (d <= 31 * 31 && d > 27 * 27) || in_circle(x, y, -10, -9, 5) ||
           in_circle(x, y, 10, -9, 5) || (y > 8 && mouth <= 20 * 20 && mouth > 16 * 16);
}

box_t stamp(paint_t *p, int x, int y)
{
    pen_t pen = {canvas(p), NULL, p->colour, 0, true, 1};
    for (int row = -STAMP_HALF; row < STAMP_HALF; row++)
        for (int i = -STAMP_HALF; i < STAMP_HALF; i++)
            if (stamp_covers(p->size[STAMP], 2 * i + 1, 2 * row + 1))
                run(&pen, y + row, x + i, x + i + 1);
    return around(p, x, y, x, y);
}
