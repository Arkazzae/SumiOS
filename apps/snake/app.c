/* Snake. The field is 16 x 7 cells under a strip with the score. Every frame each cell works out
 * what it shows, and only the cells whose look changed are drawn again, each clipped to itself. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "snake.h"
#include "text.h"

/* Positions are in 1/256 px. */
enum {
    CELL = 15,
    TOP = 30,
    HALF = CELL * 128, /* From the middle of a cell to its edge. */
    REACH = 8 * 256,   /* Body pieces go on past the edge, so their round ends are never seen. */
    BODY_W = 2688,     /* 10.5 px */
    SHADE_W = 2944,    /* 11.5 px */
    DROP = 307,        /* The shade lies 1.2 px lower. */
    DOT_R = 538,       /* 2.1 px */
    BULGE = 20,        /* How much wider the body is where an apple goes down, in 1/16 px. */
    HEAD_LIFT = 102,   /* The head is 0.4 px above the way, */
    HEAD_SHADE = 205,  /* and its shade 0.8 px below. */
    DARKEN_AFTER = 450000,
};

/* Colours of the approved picture. */
enum {
    BAR = 0xF27F6E,
    LETTERS = 0x3A0D12,
    LIGHT = 0xFFA99B,
    DARKER = 0xFF9C8C,
    DIM = 0xC98A80,
    GREEN = 0x0F6B66,
    DEEP = 0x0A4A48,
    HEAD = 0x148078,
    SPOT = 0x3FB5A6,
};

/* Flags of a look. Above them are the phase, then where the head looks before a turn, plus one. */
enum { DARK = 1, WORDS = 2, PHASE = 4, GLANCE = 32 };

static const int8_t step_x[4] = {0, 1, 0, -1}, step_y[4] = {-1, 0, 1, 0};

/* Where the corner curve is after each eighth of its length, as its parameter in 1/256. */
static const uint16_t corner_t[9] = {0, 27, 58, 92, 128, 164, 198, 229, 256};

/* One corner of the head, a rounded rectangle 16 x 14 px with the system's corner curve. */
static const int16_t head_corner[9] = {0, 26, 103, 232, 410, 639, 920, 1266, 1792};

static gfx_ink_t ink(uint32_t rgb)
{
    return (gfx_ink_t){gfx_rgb(rgb >> 16, rgb >> 8 & 255, rgb & 255), 255};
}

static gfx_rect_t cell_rect(int cell)
{
    int row = cell / COLS;
    /* The bottom row of cells also fills the hidden last row of the screen. */
    return (gfx_rect_t){(int16_t)(cell % COLS * CELL), (int16_t)(TOP + row * CELL), CELL,
                        (int16_t)(row == ROWS - 1 ? CELL + 1 : CELL)};
}

static gfx_point_t centre(int cell)
{
    return (gfx_point_t){cell % COLS * CELL * 256 + HALF, (TOP + cell / COLS * CELL) * 256 + HALF};
}

static gfx_point_t toward(gfx_point_t p, int way, int32_t distance)
{
    return (gfx_point_t){p.x + step_x[way] * distance, p.y + step_y[way] * distance};
}

static bool straight(int ways)
{
    return (ways & 3) == ((ways >> 2 & 3) ^ 2);
}

static int curve_t(int s)
{
    int i = s >> 5, f = s & 31;
    return i >= 8 ? WHOLE : corner_t[i] + (corner_t[i + 1] - corner_t[i]) * f / 32;
}

/* The point at `s` of the way through a cell, from 0 at the side it came from to WHOLE at the
 * side it goes to. A corner is the quadratic curve with the middle of the cell as control point. */
static gfx_point_t along(int cell, int ways, int s)
{
    gfx_point_t c = centre(cell);
    gfx_point_t in = toward(c, ways >> 2 & 3, HALF), out = toward(c, ways & 3, HALF);
    if (straight(ways))
        return (gfx_point_t){in.x + (out.x - in.x) * s / WHOLE, in.y + (out.y - in.y) * s / WHOLE};
    int64_t t = curve_t(s), u = WHOLE - t;
    return (gfx_point_t){
        (gfx_fx_t)((u * u * in.x + 2 * t * u * c.x + t * t * out.x) / (WHOLE * WHOLE)),
        (gfx_fx_t)((u * u * in.y + 2 * t * u * c.y + t * t * out.y) / (WHOLE * WHOLE))};
}

/* The direction of the way at `s`, in 1/4096. */
static void heading(int ways, int s, int16_t *dx, int16_t *dy)
{
    int in = ways >> 2 & 3, out = ways & 3, t = straight(ways) ? WHOLE : curve_t(s);
    int x = -(WHOLE - t) * step_x[in] + t * step_x[out];
    int y = -(WHOLE - t) * step_y[in] + t * step_y[out];
    float length = sqrtf((float)(x * x + y * y));
    *dx = (int16_t)lroundf(x * 4096.0f / length);
    *dy = (int16_t)lroundf(y * 4096.0f / length);
}

/* A cell's piece of body from `start` to `end`, as one stroke. */
static void piece(gfx_surface_t *s, int cell, int ways, int start, int end, gfx_fx_t width,
                  gfx_fx_t drop, gfx_ink_t colour)
{
    gfx_point_t p[12];
    int n = 0;
    if (start == 0)
        p[n++] = toward(centre(cell), ways >> 2 & 3, HALF + REACH);
    p[n++] = along(cell, ways, start);
    for (int k = 32; k < end && !straight(ways); k += 32)
        if (k > start)
            p[n++] = along(cell, ways, k);
    p[n++] = along(cell, ways, end);
    if (end == WHOLE)
        p[n++] = toward(centre(cell), ways & 3, HALF + REACH);
    for (int i = 0; i < n; i++)
        p[i].y += drop;
    gfx_polyline(s, p, n, width, colour);
}

/* A point `ahead` and `aside` of `c` for a head that looks along dx, dy. */
static gfx_point_t from_head(gfx_point_t c, int dx, int dy, int ahead, int aside)
{
    return (gfx_point_t){c.x + (ahead * dx - aside * dy) / 4096,
                         c.y + (ahead * dy + aside * dx) / 4096};
}

static void head_outline(gfx_point_t c, int dx, int dy, gfx_point_t out[36])
{
    for (int corner = 0; corner < 4; corner++) {
        int ahead = corner == 1 || corner == 2 ? 1 : -1, aside = corner >= 2 ? 1 : -1;
        for (int k = 0; k < 9; k++) {
            int i = corner % 2 ? 8 - k : k; /* Every corner runs the same way round. */
            out[corner * 9 + k] = from_head(c, dx, dy, ahead * (2048 - head_corner[i]),
                                            aside * (1792 - head_corner[8 - i]));
        }
    }
}

static void draw_head(gfx_surface_t *s, const look_t *k)
{
    gfx_point_t outline[36], c = {k->head.x, k->head.y - HEAD_LIFT};
    head_outline((gfx_point_t){k->head.x, k->head.y + HEAD_SHADE}, k->head_dx, k->head_dy, outline);
    gfx_polygon(s, outline, 36, ink(DEEP));
    head_outline(c, k->head_dx, k->head_dy, outline);
    gfx_polygon(s, outline, 36, ink(HEAD));
    for (int side = -1; side <= 1; side += 2) {
        gfx_point_t eye = from_head(c, k->head_dx, k->head_dy, 666, side * 922);
        gfx_point_t pupil = from_head(c, k->head_dx, k->head_dy, 922, side * 922);
        /* The eyes follow a turn that is waiting for the next cell. */
        if (k->flags >= GLANCE) {
            int way = k->flags / GLANCE - 1;
            pupil = (gfx_point_t){eye.x + step_x[way] * 256, eye.y + step_y[way] * 256};
        }
        gfx_circle(s, eye.x, eye.y, 742, ink(0xFFFFFF));
        gfx_circle(s, pupil.x, pupil.y, 384, ink(LETTERS));
    }
}

static void draw_apple(gfx_surface_t *s, int cell)
{
    gfx_point_t c = centre(cell);
    gfx_circle(s, c.x, c.y + 410, 1510, ink(0x8F1220));
    gfx_circle(s, c.x, c.y + 205, 1459, ink(0xC81E34));
    gfx_circle(s, c.x - 512, c.y - 282, 358, ink(0xFFB7B0));
    gfx_point_t stalk[2] = {{c.x, c.y - 1024}, {c.x + 205, c.y - 1792}};
    gfx_polyline(s, stalk, 2, 384, ink(LETTERS));
    gfx_point_t leaf[4] = {{c.x + 256, c.y - 1382},
                           {c.x + 870, c.y - 2150},
                           {c.x + 1638, c.y - 2048},
                           {c.x + 973, c.y - 1280}};
    gfx_polygon(s, leaf, 4, ink(0x1E7A4F));
}

static int text(gfx_surface_t *s, int x, int y, const char *line, os_font_t font, gfx_align_t align,
                uint32_t colour)
{
    gfx_style_t style = {os_font(font), align, 0, ink(colour)};
    return gfx_text(s, x, y, line, strlen(line), &style);
}

/* What the field says over the game, clipped to the cell being drawn. */
static void words(gfx_surface_t *s, const snake_t *a)
{
    const game_t *g = &a->game;
    if (g->phase == READY) {
        text(s, GFX_W / 2, 117, text_in(os_language(), TEXT_START), OS_FONT_15_BOLD, GFX_CENTER,
             LETTERS);
        return;
    }
    if (g->phase == PAUSED) {
        text(s, GFX_W / 2, 86, text_in(os_language(), TEXT_PAUSED), OS_FONT_19_BOLD, GFX_CENTER,
             LIGHT);
        text(s, GFX_W / 2, 106, text_in(os_language(), TEXT_RESUME), OS_FONT_12, GFX_CENTER, DIM);
        return;
    }
    char line[32];
    snprintf(line, sizeof line, "%d", g->score);
    gfx_number_style_t big = {GFX_FX(44), GFX_CENTER, true, ink(LIGHT)};
    gfx_number(s, GFX_FX(GFX_W / 2), GFX_FX(82), line, &big);
    text_best_score(os_language(), line, sizeof line, a->best);
    const char *says = g->phase == WON             ? text_in(os_language(), TEXT_WON)
                       : g->score > a->best_before ? text_in(os_language(), TEXT_NEW_BEST)
                                                   : line;
    text(s, GFX_W / 2, 104, says, OS_FONT_15_BOLD, GFX_CENTER, LIGHT);
    text(s, GFX_W / 2, 124, text_in(os_language(), TEXT_AGAIN), OS_FONT_12, GFX_CENTER, DIM);
}

static void darken(gfx_surface_t *s, gfx_rect_t r)
{
    uint16_t night = ink(LETTERS).value;
    for (int y = r.y; y < r.y + r.h; y++) {
        uint16_t *p = (uint16_t *)(void *)((uint8_t *)s->pixels + y * s->stride);
        for (int x = r.x; x < r.x + r.w; x++)
            p[x] = gfx_mix565(p[x], night, 170);
    }
}

static void draw_cell(gfx_surface_t *s, const snake_t *a, int cell, const look_t *k)
{
    gfx_rect_t r = cell_rect(cell);
    gfx_surface_clip(s, &r);
    gfx_clear(s, ink((cell / COLS + cell % COLS) % 2 ? LIGHT : DARKER).value);
    int tail = k->tail_ways ? game_next(cell, (k->tail_ways >> 2 & 3) ^ 2) : NONE;
    for (int layer = 0; layer < 2; layer++) {
        gfx_fx_t width = layer ? BODY_W : SHADE_W, drop = layer ? 0 : DROP;
        gfx_ink_t colour = ink(layer ? GREEN : DEEP);
        if (k->ways)
            piece(s, cell, k->ways, k->start, k->end, width, drop, colour);
        if (tail != NONE)
            piece(s, tail, k->tail_ways, k->tail_start, WHOLE, width, drop, colour);
        if (k->bulge_r)
            gfx_circle(s, k->bulge.x, k->bulge.y + drop, k->bulge_r * 16 + (width - BODY_W) / 2,
                       colour);
    }
    if (k->dot) {
        gfx_point_t c = centre(cell);
        gfx_circle(s, c.x, c.y, DOT_R * k->dot / 64, ink(SPOT));
    }
    if (k->apple)
        draw_apple(s, k->apple - 1);
    if (k->head_dx || k->head_dy)
        draw_head(s, k);
    if (k->flags & DARK)
        darken(s, r);
    if (k->flags & WORDS)
        words(s, a);
}

/* Everything that moves, worked out once per frame. */
typedef struct {
    int progress, tail_start, behind;
    gfx_point_t head, bulge;
    int16_t dx, dy;
    int bulge_r;
    gfx_rect_t head_box, bulge_box, words_box;
    uint8_t flags;
} pose_t;

static bool overlaps(gfx_rect_t a, gfx_rect_t b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/* The pixels that points from x0, y0 to x1, y1 can touch. */
static gfx_rect_t box(int32_t x0, int32_t y0, int32_t x1, int32_t y1)
{
    return (gfx_rect_t){(int16_t)(x0 >> 8), (int16_t)(y0 >> 8),
                        (int16_t)((x1 >> 8) - (x0 >> 8) + 1), (int16_t)((y1 >> 8) - (y0 >> 8) + 1)};
}

static void pose_head(const game_t *g, pose_t *p)
{
    p->head = along(g->head, g->cell[g->head], p->progress);
    heading(g->cell[g->head], p->progress, &p->dx, &p->dy);
    gfx_point_t outline[36];
    int32_t x0 = INT32_MAX, y0 = INT32_MAX, x1 = INT32_MIN, y1 = INT32_MIN;
    /* The shade is the head moved down. */
    head_outline((gfx_point_t){p->head.x, p->head.y + HEAD_SHADE}, p->dx, p->dy, outline);
    for (int i = 0; i < 36; i++) {
        x0 = outline[i].x < x0 ? outline[i].x : x0;
        x1 = outline[i].x > x1 ? outline[i].x : x1;
        y0 = outline[i].y < y0 ? outline[i].y : y0;
        y1 = outline[i].y > y1 ? outline[i].y : y1;
    }
    p->head_box = box(x0, y0 - HEAD_SHADE - HEAD_LIFT, x1, y1);
}

/* An apple that was eaten moves down the body as fast as the body moves on, and is gone at the
 * tail. */
static void pose_bulge(const game_t *g, pose_t *p)
{
    int32_t way = g->ate_way - (int32_t)((g->time - g->ate_at) * WHOLE / g->period);
    int32_t tail_way = (g->steps - g->length + 1) * WHOLE + p->tail_start;
    if (!g->bulge || way <= tail_way)
        return;
    int cell = g->head;
    for (int back = g->steps - (way >> 8); back > 0; back--)
        cell = game_next(cell, (g->cell[cell] >> 2 & 3));
    p->bulge = along(cell, g->cell[cell], way & 255);
    p->bulge_r = 84 + BULGE * (way - tail_way < MIDDLE ? way - tail_way : MIDDLE) / MIDDLE;
    int32_t r = p->bulge_r * 16 + 128; /* The shade is half a pixel wider. */
    p->bulge_box = box(p->bulge.x - r, p->bulge.y - r, p->bulge.x + r, p->bulge.y + DROP + r);
}

static void pose(const snake_t *a, int64_t now, pose_t *p)
{
    const game_t *g = &a->game;
    memset(p, 0, sizeof *p);
    p->progress = game_progress(g);
    p->tail_start = g->held ? WHOLE : p->progress;
    p->behind = NONE;
    /* The round end of the tail and its shade reach back over the edge of its cell for the first
     * half of a straight cell, and for most of a corner when the tail goes up. */
    int ways = g->cell[g->tail];
    if (p->tail_start < (straight(ways) ? MIDDLE : 3 * WHOLE / 4))
        p->behind = game_next(g->tail, ways >> 2 & 3);
    pose_head(g, p);
    pose_bulge(g, p);
    bool over = g->phase == LOST || g->phase == WON;
    if (g->phase == PAUSED || (over && now >= g->time + DARKEN_AFTER)) {
        p->flags = DARK | WORDS;
        p->words_box = (gfx_rect_t){0, TOP, GFX_W, GFX_ROWS - TOP};
    } else if (g->phase == READY) {
        p->flags = WORDS;
        p->words_box = (gfx_rect_t){0, 102, GFX_W, 24};
    }
}

static look_t look_of(const snake_t *a, const pose_t *p, int cell)
{
    const game_t *g = &a->game;
    look_t k;
    memset(&k, 0, sizeof k);
    gfx_rect_t r = cell_rect(cell);
    k.ways = g->cell[cell];
    if (k.ways) {
        k.start = cell == g->tail ? (uint16_t)p->tail_start : 0;
        k.end = cell == g->head ? (uint16_t)p->progress : WHOLE;
        if (straight(k.ways) && k.start < MIDDLE && k.end >= MIDDLE)
            k.dot = (uint8_t)(MIDDLE - k.start < 64 ? MIDDLE - k.start : 64);
    }
    if (cell == p->behind) {
        k.tail_ways = g->cell[g->tail];
        k.tail_start = (uint16_t)p->tail_start;
    }
    if (overlaps(r, p->head_box)) {
        k.head = p->head;
        k.head_dx = p->dx;
        k.head_dy = p->dy;
        k.flags = (uint8_t)(g->queued ? (g->queue[0] + 1) * GLANCE : 0);
    }
    if (p->bulge_r && overlaps(r, p->bulge_box)) {
        k.bulge = p->bulge;
        k.bulge_r = (uint8_t)p->bulge_r;
    }
    if (g->apple != NONE && (g->apple == cell || g->apple == cell + COLS))
        k.apple = (uint8_t)(g->apple + 1);
    if (overlaps(r, p->words_box))
        k.flags |= (uint8_t)(p->flags | g->phase * PHASE);
    return k;
}

static void draw_strip(gfx_surface_t *s, const snake_t *a, bool score, bool best)
{
    char number[8];
    if (score) {
        gfx_surface_clip(s, &(gfx_rect_t){0, 0, GFX_W / 2, TOP});
        gfx_clear(s, ink(BAR).value);
        snprintf(number, sizeof number, "%d", a->game.score);
        int w = text(s, 12, 21, number, OS_FONT_17_BOLD, GFX_LEFT, LETTERS);
        text(s, 12 + w + 6, 21, text_in(os_language(), TEXT_SCORE), OS_FONT_12_BOLD, GFX_LEFT,
             LETTERS);
    }
    if (best) {
        gfx_surface_clip(s, &(gfx_rect_t){GFX_W / 2, 0, GFX_W / 2, TOP});
        gfx_clear(s, ink(BAR).value);
        snprintf(number, sizeof number, "%d", a->best);
        int w = text(s, GFX_W - 12, 21, number, OS_FONT_17_BOLD, GFX_RIGHT, LETTERS);
        text(s, GFX_W - 12 - w - 6, 21, text_in(os_language(), TEXT_BEST), OS_FONT_12_BOLD,
             GFX_RIGHT, LETTERS);
    }
    gfx_surface_clip(s, NULL);
}

/* Saves the best score and the game, or that there is no game to come back to. */
static void keep(const snake_t *a)
{
    saved_t saved = {0};
    if (a->game.phase == PLAYING || a->game.phase == PAUSED) {
        game_save(&a->game, &saved);
        saved.best_before = a->best_before;
    }
    os_save("best", &a->best, sizeof a->best);
    os_save("game", &saved, sizeof saved);
}

static void play(snake_t *a, int64_t now)
{
    int events = game_advance(&a->game, now);
    if (a->game.score > a->best)
        a->best = a->game.score;
    if (events & ATE)
        os_tone(1760, 30);
    if (events & CRASHED)
        os_tone(110, 300);
    if (events & FILLED)
        os_tone(1320, 400);
    if (events & (CRASHED | FILLED))
        keep(a);
}

static void new_game(snake_t *a)
{
    game_new(&a->game);
    a->best_before = a->best;
}

static void open(void *app, int64_t now)
{
    snake_t *a = app;
    (void)now;
    uint16_t best;
    if (os_load("best", &best, sizeof best) == sizeof best && best <= CELLS)
        a->best = best;
    new_game(a);
    saved_t saved;
    if (os_load("game", &saved, sizeof saved) == sizeof saved && game_load(&a->game, &saved)) {
        a->best_before = saved.best_before < a->best ? saved.best_before : a->best;
        a->best = a->best > a->game.score ? a->best : a->game.score;
    }
}

static void close(void *app)
{
    snake_t *a = app;
    if (a->game.phase == PLAYING)
        game_pause(&a->game);
    keep(a);
}

static int way_of(unsigned code)
{
    switch (code) {
    case OS_KEY_UP:
    case 'e':
    case 'E':
        return UP;
    case OS_KEY_DOWN:
    case 's':
    case 'S':
        return DOWN;
    case OS_KEY_LEFT:
    case 'a':
    case 'A':
        return LEFT;
    case OS_KEY_RIGHT:
    case 'd':
    case 'D':
        return RIGHT;
    }
    return -1;
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    snake_t *a = app;
    game_t *g = &a->game;
    int way = way_of(key->code);
    bool enter = key->code == OS_KEY_ENTER || key->code == ' ';
    if (way < 0 && !enter)
        return false;
    if (key->kind != OS_PRESS)
        return true;
    play(a, now);
    if (g->phase == READY || g->phase == PAUSED) {
        game_start(g, now);
        if (way >= 0)
            game_turn(g, way);
    } else if (g->phase == PLAYING) {
        if (enter)
            game_pause(g);
        else
            game_turn(g, way);
    } else if (enter) {
        new_game(a);
        game_start(g, now);
    }
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    snake_t *a = app;
    play(a, now);
    pose_t p;
    pose(a, now, &p);
    for (int cell = 0; cell < CELLS; cell++) {
        look_t k = look_of(a, &p, cell);
        if (a->drawn && !memcmp(&k, &a->shown[cell], sizeof k))
            continue;
        draw_cell(s, a, cell, &k);
        memcpy(&a->shown[cell], &k, sizeof k);
    }
    draw_strip(s, a, !a->drawn || a->shown_score != a->game.score,
               !a->drawn || a->shown_best != a->best);
    a->shown_score = a->game.score;
    a->shown_best = a->best;
    a->drawn = true;
    if (a->game.phase == PLAYING)
        return now;
    int64_t darken_at = a->game.time + DARKEN_AFTER;
    bool over = a->game.phase == LOST || a->game.phase == WON;
    return over && now < darken_at ? darken_at : OS_NEVER;
}

const os_app_t app_snake = {SUMIOS_API, sizeof(snake_t), open, close, key, draw};
