#include "ui/track.h"

#include "draw.h"

/* Positions along a line, and normals, have 16 fractional bits. */
typedef struct {
    int32_t x, y;
} spot_t;

/* From x0 along y0, over to y1 between xa and xb, and on to x1. In pixels. */
typedef struct {
    int16_t x0, x1, y0, y1, xa, xb;
} line_t;

enum { PIECES = 96 };

typedef struct {
    const line_t *line;
    int i;       /* The piece from `a` to `b`, `len` long, starts `done` from the beginning. */
    spot_t a, b;
    int32_t done, len;
} walk_t;

static uint32_t root(uint64_t v)
{
    uint64_t r = 0;
    for (uint64_t bit = 1ull << 44; bit; bit >>= 2) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
    }
    return (uint32_t)r;
}

static spot_t spot(const line_t *l, int i)
{
    int32_t x = l->x0 * UI_ONE + (l->x1 - l->x0) * UI_ONE / PIECES * i;
    int64_t t = min(max((x - l->xa * UI_ONE) / (l->xb - l->xa), 0), UI_ONE);
    int64_t eased = (t * t >> 16) * (3 * UI_ONE - 2 * t) >> 16;
    return (spot_t){x, l->y0 * UI_ONE + (int32_t)((l->y1 - l->y0) * eased)};
}

static void step(walk_t *w)
{
    w->done += w->len;
    w->a = w->b;
    w->b = spot(w->line, ++w->i);
    int64_t dx = w->b.x - w->a.x, dy = w->b.y - w->a.y;
    w->len = (int32_t)root((uint64_t)(dx * dx + dy * dy));
}

static walk_t walk(const line_t *line)
{
    walk_t w = {.line = line, .b = spot(line, 0)};
    step(&w);
    return w;
}

static int32_t length(const line_t *line)
{
    walk_t w = walk(line);
    while (w.i < PIECES)
        step(&w);
    return w.done + w.len;
}

/* The place `d` along the line, `aside` to its right. d never goes back. */
static gfx_point_t at(walk_t *w, int32_t d, gfx_fx_t aside)
{
    while (w->i < PIECES && w->done + w->len < d)
        step(w);
    int64_t dx = w->b.x - w->a.x, dy = w->b.y - w->a.y, on = d - w->done;
    int64_t x = w->a.x + dx * on / w->len - dy * aside * 256 / w->len;
    int64_t y = w->a.y + dy * on / w->len + dx * aside * 256 / w->len;
    return (gfx_point_t){(gfx_fx_t)((x + 128) >> 8), (gfx_fx_t)((y + 128) >> 8)};
}

static void stroke(gfx_surface_t *s, gfx_point_t a, gfx_point_t b, gfx_fx_t width, unsigned v)
{
    gfx_polyline(s, (gfx_point_t[]){a, b}, 2, width, level(v));
}

static gfx_point_t px(int x, int y)
{
    return (gfx_point_t){GFX_FX(x), GFX_FX(y)};
}

enum { SLEEPER = GFX_FX(2.4), RAIL = 460, HALF_GAUGE = GFX_FX(3.6) };

static void sleepers(gfx_surface_t *s, const line_t *line, int32_t from, int32_t to, gfx_fx_t half, unsigned v)
{
    walk_t w = walk(line);
    for (int32_t d = 4 * UI_ONE; d < to; d += 8 * UI_ONE)
        if (d >= from) {
            walk_t same = w;
            gfx_point_t a = at(&w, d, -half), b = at(&same, d, half);
            stroke(s, a, b, SLEEPER, v);
        }
}

static void rails(gfx_surface_t *s, const line_t *line, int32_t from, int32_t to, gfx_fx_t half, unsigned v)
{
    gfx_point_t p[PIECES];
    for (int side = -1; side <= 1; side += 2) {
        walk_t w = walk(line);
        int n = 0;
        for (int32_t d = from; n < PIECES; d += 3 * UI_ONE) {
            p[n++] = at(&w, min(d, to), side * half);
            if (d >= to)
                break;
        }
        gfx_polyline(s, p, n, RAIL, level(v));
    }
}

enum { MAIN = 17, SIDE = 45, PANEL = 62, PLATE = 232, PLATE_NAME = 104 };
enum { GREY = UI_OUTLINE, DARK = UI_BAR_EMPTY };
static const line_t main_line = {-6, 246, MAIN, MAIN, 0, 1}, siding = {-6, 246, MAIN, SIDE, 26, 84};
#define LEFT UI_FRAC(34) /* Along both, where the siding leaves. */

/* `most`: the width of the name. */
static void plate(gfx_surface_t *s, int y, const char *name, int most, bool on)
{
    if (!name)
        return;
    const gfx_font_t *f = on ? UI_FONT_VALUE_STRONG : UI_FONT_VALUE;
    int w = min(gfx_text_width(f, name, strlen(name), 0), most) + 18, x = PLATE - w;
    box(s, GFX_FX(x - 3), GFX_FX(y - 13), GFX_FX(w + 6), GFX_FX(26), GFX_FX(10), UI_CARD);
    box(s, GFX_FX(x), GFX_FX(y - 10), GFX_FX(w), GFX_FX(20), GFX_FX(8), on ? UI_FOCUS : UI_BUTTON);
    gfx_style_t style = ui_style(f, on ? UI_BACKGROUND : UI_STATUS, GFX_CENTER);
    label(s, x + w / 2, y + 5, name, most, &style);
}

/* Seen from above, `x` is its middle. */
static void train(gfx_surface_t *s, int x, int y, int w, unsigned v, unsigned window)
{
    box(s, GFX_FX(x - w / 2 - 2), GFX_FX(y - 10), GFX_FX(w + 4), GFX_FX(20), GFX_FX(7), UI_CARD);
    box(s, GFX_FX(x - w / 2), GFX_FX(y - 8), GFX_FX(w), GFX_FX(16), GFX_FX(5.5), v);
    box(s, GFX_FX(x + w / 2 - 9), GFX_FX(y - 5), GFX_FX(5), GFX_FX(10), GFX_FX(2), window ? window : UI_BACKGROUND);
    for (int i = 0; i < (w - 16) / 7; i++)
        box(s, GFX_FX(x - w / 2 + 5 + i * 7), GFX_FX(y - 1), GFX_FX(4), GFX_FX(2), GFX_FX(1),
            window ? window : UI_SECONDARY);
}

static void track(gfx_surface_t *s, const line_t *line, bool on)
{
    int32_t from = line == &siding ? LEFT : 0, to = length(line);
    sleepers(s, line, from ? from + UI_FRAC(12) : 0, to, GFX_FX(6), on ? GREY : DARK);
    rails(s, line, from, to, HALF_GAUGE, on ? UI_FOCUS : GREY);
}

/* A siding that ends, `laid` and `railed` from the start of the line. */
static void part(gfx_surface_t *s, int32_t laid, int32_t railed, bool on)
{
    sleepers(s, &siding, LEFT + UI_FRAC(12), laid, GFX_FX(6), on ? GREY : DARK);
    if (railed > LEFT)
        rails(s, &siding, LEFT, railed, HALF_GAUGE, on ? UI_FOCUS : GREY);
}

static void lines(gfx_surface_t *s, const ui_track_t *t)
{
    int32_t whole = length(&siding);
    int32_t some = LEFT + (int32_t)((int64_t)(whole - LEFT) * min(max(t->amount, 0), UI_ONE) >> 16);
    int stands = 86;
    gfx_rect(s, 0, 0, GFX_W, PANEL, level(UI_CARD));
    switch (t->show) {
    case UI_TRACK_READY:
    case UI_TRACK_LEAVE:
    case UI_TRACK_ASIDE:
        track(s, &main_line, false);
        track(s, &siding, true);
        if (t->show == UI_TRACK_READY)
            train(s, 86, MAIN, 38, UI_FOCUS, 0);
        else
            train(s, t->show == UI_TRACK_LEAVE ? 116 : 134, SIDE, 38, UI_FOCUS, 0);
        plate(s, MAIN, t->main, PLATE_NAME, false);
        plate(s, SIDE, t->side, PLATE_NAME, true);
        return;
    case UI_TRACK_FILE:
        part(s, whole, 0, false);
        break;
    case UI_TRACK_READ:
        part(s, some, 0, true);
        break;
    case UI_TRACK_COPY:
    case UI_TRACK_CUT:
        part(s, whole, some, t->show == UI_TRACK_COPY);
        break;
    case UI_TRACK_BUSY:
    case UI_TRACK_BACK:
        track(s, &siding, false);
        for (int x = 100; t->show == UI_TRACK_BACK && x < 142; x += 14) {
            box(s, GFX_FX(x - 6), GFX_FX(SIDE - 8), GFX_FX(12), GFX_FX(16), GFX_FX(3), UI_CARD);
            stroke(s, px(x - 3, SIDE - 3), px(x + 3, SIDE + 3), GFX_FX(2.2), UI_FOCUS);
            stroke(s, px(x - 3, SIDE + 3), px(x + 3, SIDE - 3), GFX_FX(2.2), UI_FOCUS);
        }
        break;
    case UI_TRACK_GAUGE:
        part(s, UI_FRAC(118), UI_FRAC(118), true);
        sleepers(s, &siding, UI_FRAC(124), whole, GFX_FX(11), DARK);
        rails(s, &siding, UI_FRAC(124), whole, GFX_FX(8.6), GREY);
        break;
    case UI_TRACK_LONG:
        part(s, UI_FRAC(150), UI_FRAC(150), true);
        stands = 56;
        break;
    case UI_TRACK_BROKEN:
        part(s, whole, UI_FRAC(122), true);
        rails(s, &siding, UI_FRAC(156), whole, HALF_GAUGE, UI_FOCUS);
        stroke(s, px(128, SIDE - 1), px(142, SIDE - 7), GFX_FX(1.8), UI_FOCUS);
        stroke(s, px(131, SIDE + 6), px(146, SIDE + 2), GFX_FX(1.8), UI_FOCUS);
        break;
    default:
        track(s, &siding, true);
        break;
    }
    track(s, &main_line, true);
    train(s, stands, MAIN, 38, UI_FOCUS, 0);
    if (t->show == UI_TRACK_LOCKED) {
        box(s, GFX_FX(125), GFX_FX(SIDE - 14), GFX_FX(28), GFX_FX(28), GFX_FX(10), UI_CARD);
        gfx_icon(s, &gfx_icon_lock, GFX_FX(139), GFX_FX(SIDE), GFX_FX(24), level(UI_FOCUS));
    } else if (t->show == UI_TRACK_LONG) {
        /* It is there twice as long as the track, which ends at the buffer. */
        train(s, 163, SIDE, 130, GREY, UI_CARD);
        stroke(s, px(148, SIDE - 13), px(148, SIDE + 13), GFX_FX(8), UI_CARD);
        stroke(s, px(148, SIDE - 12), px(148, SIDE + 12), GFX_FX(4), UI_FOCUS);
    }
    plate(s, MAIN, t->main, PLATE_NAME, true);
    plate(s, SIDE, t->side, t->show == UI_TRACK_BACK ? 76 : PLATE_NAME, false); /* Beside the crosses. */
}

static void choices(gfx_surface_t *s, int y, const char *const names[2], int selected)
{
    int n = names[1] ? 2 : 1, w = names[1] ? 111 : 232;
    for (int i = 0; i < n; i++) {
        bool on = i == selected;
        int x = 4 + i * (w + 10);
        gfx_style_t style = ui_style(UI_FONT_VALUE_STRONG, on ? UI_BACKGROUND : UI_FOCUS, GFX_CENTER);
        box(s, GFX_FX(x), GFX_FX(y), GFX_FX(w), GFX_FX(26), GFX_FX(9), on ? UI_FOCUS : UI_SHEET);
        label(s, x + w / 2, y + 18, names[i], w - 12, &style);
    }
}

void ui_track(gfx_surface_t *s, const ui_track_t *t)
{
    gfx_style_t title = ui_style(UI_FONT_APP, UI_FOCUS, GFX_CENTER);
    gfx_style_t line = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_CENTER);
    bool asks = t->choices[0];
    lines(s, t);
    label(s, 120, asks ? 81 : 84, t->title, 232, &title);
    label(s, 120, asks ? 98 : 104, t->lines[0], 232, &line);
    if (asks)
        choices(s, 106, t->choices, t->selected);
    else
        label(s, 120, 121, t->lines[1], 232, &line);
}

enum { ROWS_X = 48, PITCH = 26 };

/* The line to row `i`, or to a buffer in its place. */
static void lead(gfx_surface_t *s, int i, bool on, bool buffer)
{
    int16_t y = (int16_t)(42 + PITCH * i);
    line_t line = {-6, (int16_t)(ROWS_X + (buffer ? -6 : 2)), 42, y, 2, 40};
    int32_t whole = length(&line);
    if (on)
        sleepers(s, &line, 0, whole, GFX_FX(6), GREY);
    rails(s, &line, 0, whole, on ? HALF_GAUGE : 0, on ? UI_FOCUS : DARK);
    if (buffer)
        stroke(s, px(ROWS_X - 6, y - 5), px(ROWS_X - 6, y + 5), GFX_FX(3), GREY);
}

void ui_track_list(gfx_surface_t *s, const ui_track_list_t *l)
{
    gfx_style_t title = ui_style(UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    label(s, 12, 22, l->title, 170, &title);
    ui_status(s, &l->status);
    for (int i = 0; i < l->count; i++)
        if (i != l->selected)
            lead(s, i, false, false);
    if (l->hint[0])
        lead(s, l->count, false, true);
    if (l->selected >= 0 && l->selected < l->count)
        lead(s, l->selected, true, false);
    for (int i = 0; i < l->count; i++) {
        bool on = i == l->selected;
        int y = 30 + PITCH * i, x = on ? ROWS_X - 4 : ROWS_X, right = on ? 236 : 232;
        gfx_style_t value = ui_style(UI_FONT_VALUE, on ? UI_ON_FOCUS_SECONDARY : UI_SECONDARY, GFX_RIGHT);
        gfx_style_t name = ui_style(on ? UI_FONT_ROW_FOCUS : UI_FONT_ROW, on ? UI_BACKGROUND : UI_FOCUS, GFX_LEFT);
        box(s, GFX_FX(x), GFX_FX(on ? y - 1 : y), GFX_FX(right - x), GFX_FX(on ? 26 : 24), GFX_FX(9),
            on ? UI_FOCUS : UI_CARD);
        int used = label(s, right - 10, y + 17, l->rows[i].value, 80, &value);
        label(s, ROWS_X + 9, y + 17, l->rows[i].name, right - 18 - used - ROWS_X - 9, &name);
    }
    gfx_style_t hint = ui_style(UI_FONT_VALUE, UI_STATUS, GFX_CENTER);
    for (int i = 0; i < 3; i++)
        label(s, 142, 84 + 17 * i, l->hint[i], 188, &hint);
}

void ui_track_warning(gfx_surface_t *s, const ui_track_warning_t *w)
{
    gfx_style_t title = ui_style(UI_FONT_TITLE, UI_FOCUS, GFX_LEFT);
    gfx_style_t body = ui_style(UI_FONT_VALUE, 13, GFX_LEFT);
    gfx_style_t note = ui_style(&gfx_font_inter_12_500, UI_SECONDARY, GFX_LEFT);
    ui_wrap_t text;
    label(s, 12, 22, w->title, 216, &title);
    ui_wrap(w->body, 224, &text);
    for (int i = 0; i < text.lines; i++)
        gfx_text_ellipsis(s, 12, 43 + 17 * i, text.line[i], text.len[i], 224, &body);
    label(s, 12, 96, w->note, 224, &note);
    choices(s, 105, w->choices, w->selected);
}

void ui_boot_key(gfx_surface_t *s, const char *key, const char *does)
{
    enum { Y = 119 };
    int w = gfx_text_width(UI_FONT_STATUS, key, strlen(key), 0) + 12;
    int all = w + 6 + gfx_text_width(&gfx_font_inter_12_500, does, strlen(does), 0), x = 120 - all / 2;
    gfx_style_t name = ui_style(UI_FONT_STATUS, UI_FOCUS, GFX_CENTER);
    gfx_style_t text = ui_style(&gfx_font_inter_12_500, UI_STATUS, GFX_LEFT);
    box(s, GFX_FX(x), GFX_FX(Y - 12), GFX_FX(w), GFX_FX(16), GFX_FX(5), UI_BUTTON);
    label(s, x + w / 2, Y, key, w, &name);
    label(s, x + w + 6, Y, does, 160, &text);
}
