/* The look of Sushi: maki, chopsticks, the board, the plate and the belt. */
#pragma once
#include <math.h>

#include "state.h"

enum {
    SALMON = 0xff8f6b,
    DEEP = 0xf2734c,
    INK = 0x1a1720,
    RICE = 0xfffaf0,
    GRAIN = 0xe9dfcb,
    NORI = 0x17322a,
    SOFT = 0x6b6470,
    BELT = 0x3d3947,
    SCALE = 0x4b4656,
    EDGE = 0x2a2632,
    STICK = 0xf6c263,
    STICK_LOW = 0xc98a2e,
    PALE = 0xcfc8d6,
    BAD = 0xb3122e,
    WOOD = 0xf3c98b,
    WOOD_LOW = 0xdba765,
    VEIN = 0xe8b974,
    BROWN = 0x6e2c18, /* Second rank of text on salmon, */
    FADED = 0x8a3a22, /* and what does not fit. */
    GINGER = 0xf59bb0,
};

static const unsigned fillings[KINDS] = {0xff7a4a, 0xffc93c, 0xd5203f,
                                         0x5bb450, 0x9b5cc4, 0x3f97d3};
static const unsigned on_filling[KINDS] = {INK, INK, WHITE, INK, WHITE, INK};
/* The same on the dark band, where the red and the purple are too dark for text. */
static const unsigned kind_text[KINDS] = {0xff7a4a, 0xffc93c, 0xff7a90,
                                          0x5bb450, 0xd3a2f2, 0x7cc0ee};

static double ease(double t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return 1 - (1 - t) * (1 - t) * (1 - t);
}

/* One maki from above. `centre` is the colour in the middle, `mark` at most two characters. */
static void maki(gfx_surface_t *s, double x, double y, double r, unsigned centre, unsigned text,
                 const char *mark, bool pale)
{
    circle(s, x, y, r, pale ? 0x5c6b64 : NORI);
    circle(s, x, y, r - (r > 24 ? 3 : 1.8), RICE);
    if (r > 24)
        for (int i = 0; i < 16; i++) {
            static const int8_t c[] = {100,  92,  71,  38,  0, -38, -71, -92,
                                       -100, -92, -71, -38, 0, 38,  71,  92};
            double q = r * (i & 1 ? .74 : .82), u = c[i] / 100., v = c[(i + 12) % 16] / 100.;
            line(s, x + u * q - v * 2, y + v * q + u * 2, x + u * q + v * 2, y + v * q - u * 2, 1.6,
                 GRAIN);
        }
    circle(s, x, y, r > 24 ? r * .62 : r - 4.6, pale ? 0xd8d2c8 : centre);
    if (!*mark)
        return;
    os_font_t f = r > 16 ? SmallB : CaptionB;
    if (width(mark, f) > 2 * r - 9)
        f = CaptionB;
    label(s, (int)(x + .5), (int)(y + (f == SmallB ? 5 : 4) + .5), mark, f, pale ? SOFT : text,
          GFX_CENTER, 60);
}

/* The maki of an operation. One that makes a coded form has its colours the other way round. */
static void piece(gfx_surface_t *s, double x, double y, double r, int op, bool pale)
{
    if (op >= OPS) {
        maki(s, x, y, r, 0xe9e2d3, INK, "8K", pale);
        return;
    }
    const op_info_t *o = &op_info[op];
    unsigned centre = fillings[o->kind], text = on_filling[o->kind];
    if (o->back) {
        text = kind_text[o->kind];
        centre = INK;
    }
    maki(s, x, y, r, centre, text, o->glyph, pale);
}

static void stick(gfx_surface_t *s, double x, double y, double u, double v, double thick)
{
    double dx = u - x, dy = v - y, l = sqrtf((float)(dx * dx + dy * dy));
    double nx = -dy / l, ny = dx / l, a = thick / 2, b = 1.1;
    if (ny < 0) {
        nx = -nx;
        ny = -ny;
    }
    double e = a + 1.3, f = b + 1.3, gx = u + dx / l * 1.3, gy = v + dy / l * 1.3;
    const gfx_point_t outline[] = {{FX(x + nx * e), FX(y + ny * e)},
                                   {FX(x - nx * e), FX(y - ny * e)},
                                   {FX(gx - nx * f), FX(gy - ny * f)},
                                   {FX(gx + nx * f), FX(gy + ny * f)}};
    const gfx_point_t body[] = {{FX(x + nx * a), FX(y + ny * a)},
                                {FX(x - nx * a), FX(y - ny * a)},
                                {FX(u - nx * b), FX(v - ny * b)},
                                {FX(u + nx * b), FX(v + ny * b)}};
    const gfx_point_t shade[] = {{FX(x + nx * a), FX(y + ny * a)},
                                 {FX(x), FX(y)},
                                 {FX(u), FX(v)},
                                 {FX(u + nx * b), FX(v + ny * b)}};
    gfx_polygon(s, outline, 4, ink(INK));
    gfx_polygon(s, body, 4, ink(STICK));
    gfx_polygon(s, shade, 4, ink(STICK_LOW));
}

/* From the owner's hand below the screen, one on each side of the piece. */
static void hold_up(gfx_surface_t *s, double x, double y, double r)
{
    stick(s, x - r - 11, 142, x - r + 1, y - 3, 6);
    stick(s, x + r + 11, 142, x + r - 1, y - 3, 6);
}

/* From the left, over the belt. */
static void hold_side(gfx_surface_t *s, double x, double y, double r)
{
    stick(s, -6, y - r - 3, x + 5, y - r + 1, 5.5);
    stick(s, -6, y + r + 3, x + 5, y + r - 1, 5.5);
}

static void plate(gfx_surface_t *s, int y, int h)
{
    box(s, 5, y + 3, 230, h, 12, DEEP);
    box(s, 5, y, 230, h, 12, WHITE);
}

static void wood(gfx_surface_t *s)
{
    fill(s, 0, 0, 240, 28, WOOD);
    fill(s, 0, 28, 240, 2, WOOD_LOW);
    line(s, 0, 8, 240, 6, 1, VEIN);
    line(s, 0, 23, 240, 25, 1, VEIN);
}

/* The steps on the board. The last one flies in from the tray. `held` when the sticks choose. */
static void board(app_t *a, gfx_surface_t *s, bool held)
{
    wood(s);
    int before = a->sum != NO_OP, all = pieces(a);
    double t = held ? 1 : ease((double)(a->now - a->moved) / 260000);
    for (int i = 0; i < all; i++) {
        bool hash = before && !i;
        int k = i - before;
        const step_t *st = hash ? NULL : &a->step[k];
        double x = 20 + i * 30, y = 14, r = 12.5;
        bool on = held && k == a->at && !hash;
        if (i == all - 1 && t < 1) {
            x = 27 + (x - 27) * t;
            y = 110 + (y - 110) * t;
            r = 17 - 4.5 * t;
        }
        if (on) {
            y += 3;
            stick(s, x - 22, -6, x - 11, y + 2, 5.5);
            stick(s, x + 22, -6, x + 11, y + 2, 5.5);
        }
        bool off = !hash && st->off;
        piece(s, x, y, r, hash ? a->sum : st->op, off || (held && !hash && k > a->at));
        if (off)
            line(s, x - 9, y + 9, x + 9, y - 9, 2.4, BAD);
        else if (!hash && k == a->broke) {
            line(s, x + 4, y - 14, x - 2, y - 3, 3, WOOD);
            line(s, x - 2, y - 3, x + 3, y + 2, 3, WOOD);
            line(s, x + 3, y + 2, x - 3, y + 14, 3, WOOD);
        }
    }
}

static void belt(gfx_surface_t *s, double at)
{
    const gfx_rect_t lane = {0, 0, 48, GFX_ROWS};
    double shift = at * 36 - (int)(at * 2) * 18;
    fill(s, 0, 0, 48, 135, EDGE);
    gfx_surface_clip(s, &lane);
    for (int i = -2; i < 11; i++) {
        double y = 135 - i * 18 - shift;
        circle(s, 24, y, 27, EDGE);
        circle(s, 24, y, 25.6, i & 1 ? BELT : SCALE);
    }
    gfx_surface_clip(s, NULL);
}

static void scrollbar(gfx_surface_t *s, double x, double y, double h, int first, int seen, int all,
                      unsigned c)
{
    if (all <= seen)
        return;
    double l = h * seen / all;
    if (l < 8)
        l = 8;
    box(s, x, y + (h - l) * first / (all - seen), 3, l, 1.5, c);
}

enum { BY_DISH = 122 }; /* Room for the words beside it. */

/* An empty plate from above, with the sticks laid beside it. */
static void dish(gfx_surface_t *s, double x, double y, double r)
{
    circle(s, x - 3, y + 4, r, DEEP);
    circle(s, x, y, r, NORI);
    circle(s, x, y, r - 3, RICE);
    ring(s, x, y, r - 11, 1.6, GRAIN);
    stick(s, x + r + 9, y + r + 4, x + r - 8, y - r + 2, 5.5);
    stick(s, x + r + 20, y + r - 2, x + r - 1, y - r - 1, 5.5);
}

/* A card on the plate, in the sticks' way. */
static void card_dish(gfx_surface_t *s, double x, double y, double r, bool cracked)
{
    dish(s, x, y, r);
    sd_card(s, x - 17, y - 23, 46, NORI, STICK);
    if (cracked) {
        const gfx_point_t p[] = {{FX(x - 20), FX(y + 2)},
                                 {FX(x - 8), FX(y - 4)},
                                 {FX(x + 2), FX(y + 5)},
                                 {FX(x + 20), FX(y - 2)}};
        gfx_polyline(s, p, 4, FX(3), ink(RICE));
    }
}

/* A computer with a face like the plate. `lit` when it is there. */
static void computer(gfx_surface_t *s, double x, double y, double k, bool lit)
{
    box(s, x, y, 66 * k, 46 * k, 6 * k, NORI);
    box(s, x + 4 * k, y + 4 * k, 58 * k, 36 * k, 3 * k, lit ? RICE : 0x24493e);
    box(s, x - 8 * k, y + 46 * k, 82 * k, 7 * k, 3.5 * k, INK);
    box(s, x + 23 * k, y + 46 * k, 20 * k, 2.6 * k, 1.3 * k, BELT);
}

/* Keep and Delete, or Replace, at the right of a dark row, the chosen one on a pill. Returns their
 * width. */
static int choices(gfx_surface_t *s, int right, int y, bool yes, const char *no_text,
                   const char *yes_text)
{
    const char *two[] = {no_text, yes_text};
    int w[2] = {width(two[0], CaptionB), width(two[1], CaptionB)};
    int x = right - w[0] - w[1] - 28;
    for (int i = 0; i < 2; i++) {
        if (i == yes)
            box(s, x, y - 13, w[i] + 12, 18, 7, STICK);
        fit(x + 6, y, two[i], CaptionB, i == yes ? INK : PALE, 120);
        x += w[i] + 16;
    }
    return w[0] + w[1] + 28;
}

/* A row of a list in the look of the menu: dark under the sticks. */
static void row_ground(gfx_surface_t *s, int y, int h, bool on)
{
    if (on)
        box(s, 5, y, 230, h, 10, INK);
}
