/* Paint. The whole screen is the canvas, 16 colours at 4 bits a pixel. The arrows move the
 * brush, Space paints, Tab chooses the tool, Backspace undoes the last stroke and Esc goes to the
 * gallery of drawings, which are BMP files on the card.
 *
 * The screen is drawn again only where something changed: the canvas is copied into a box around
 * the change, and the brush, the colour bar and a shape being pulled out are drawn over it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paint.h"
#include "text.h"

enum {
    BAR_FOR = 1500000,     /* The colour bar stays this long after a choice, */
    MESSAGE_FOR = 4000000, /* and a message this long. */
    SAVE_AFTER = 3000000,  /* Saving starts when nothing happened for this long. */
    BAR_TOP = 104,         /* The chosen colour reaches up to here. */
    STRIP_TOP = 113,
    /* Holding an arrow: one pixel at once, then after a pause from slow to fast. */
    HOLD = 300000,
    RAMP = 1000000,
    SLOW = 12, /* Pixels per second. */
    FAST = 150,
    /* Rolling: 1 g gives this many pixels per second per second, worked out in steps of TICK. */
    ROLL = 600,
    TICK = 4000,
    DEAD = 30,       /* Less lean than this, in 1/1000 g, counts as level, */
    LEAN_MAX = 1000, /* and more than this rolls no faster, even when the device is shaken. */
    SPRAY_RATE = 30, /* Dots per second for each pixel of radius. */
    PLACE_VERSION = 1,
};

enum { UP_BIT = 1, DOWN_BIT = 2, LEFT_BIT = 4, RIGHT_BIT = 8 };

typedef struct {
    uint8_t version, tool, colour, hinted;
    uint8_t size[TOOLS];
    int16_t x, y; /* The brush, in pixels. */
    char name[OS_NAME_MAX + 1];
} place_t;

/* The tools, as outlines in a square of 256 units. */
static const uint8_t pencil_icon[] = {
    65,  183, 30,  193, 189, 24,  195, 30,  129, 226, 61,  193, 232, 67,  226, 73,  129,
    217, 82,  193, 212, 87,  206, 82,  129, 174, 50,  193, 169, 44,  174, 39,  65,  152,
    61,  131, 195, 104, 116, 183, 73,  140, 65,  55,  163, 193, 57,  156, 61,  161, 129,
    95,  195, 193, 100, 199, 93,  201, 129, 49,  211, 193, 43,  213, 45,  207, 0};
static const uint8_t brush_icon[] = {
    65,  199, 29,  193, 205, 24,  211, 30,  129, 226, 45,  193, 232, 51,  227, 57,  129,
    161, 127, 193, 155, 133, 149, 127, 129, 129, 107, 193, 123, 101, 129, 95,  65,  96,
    108, 131, 148, 160, 128, 180, 76,  128, 65,  50,  154, 193, 59,  145, 68,  154, 129,
    102, 188, 193, 111, 197, 102, 206, 129, 101, 207, 193, 92,  216, 79,  218, 129, 45,
    222, 193, 32,  224, 34,  211, 129, 38,  177, 193, 40,  164, 49,  155, 0};
static const uint8_t spray_icon[] = {
    65,  80,  127, 194, 80,  110, 87,  103, 94,  96,  111, 96,  129, 169, 96,  194, 186, 96,
    193, 103, 200, 110, 200, 127, 129, 200, 209, 194, 200, 226, 193, 233, 186, 240, 169, 240,
    129, 111, 240, 194, 94,  240, 87,  233, 80,  226, 80,  209, 65,  107, 40,  131, 173, 40,
    173, 72,  107, 72,  65,  67,  18,  200, 73,  18,  77,  22,  81,  26,  81,  32,  81,  38,
    77,  42,  73,  46,  67,  46,  62,  46,  58,  42,  54,  38,  54,  32,  54,  26,  58,  22,
    62,  18,  67,  18,  65,  29,  6,   200, 34,  6,   38,  10,  42,  14,  42,  19,  42,  25,
    38,  29,  34,  33,  29,  33,  23,  33,  19,  29,  15,  25,  15,  19,  15,  14,  19,  10,
    23,  6,   29,  6,   65,  29,  46,  200, 34,  46,  38,  50,  42,  54,  42,  59,  42,  65,
    38,  69,  34,  73,  29,  73,  23,  73,  19,  69,  15,  65,  15,  59,  15,  54,  19,  50,
    23,  46,  29,  46,  65,  67,  63,  200, 73,  63,  77,  67,  81,  71,  81,  77,  81,  82,
    77,  86,  73,  90,  67,  90,  62,  90,  58,  86,  54,  82,  54,  77,  54,  71,  58,  67,
    62,  63,  67,  63,  65,  107, 163, 131, 173, 163, 173, 136, 107, 136, 0};
static const uint8_t fill_icon[] = {
    65,  93,  36,  193, 104, 24,  115, 35,  129, 197, 117, 193, 208, 128, 197, 139, 129,
    123, 213, 193, 112, 224, 101, 212, 129, 27,  132, 193, 16,  120, 27,  108, 65,  217,
    161, 193, 221, 152, 225, 161, 129, 241, 191, 193, 245, 200, 241, 209, 129, 236, 223,
    193, 232, 232, 222, 232, 129, 218, 232, 193, 208, 232, 205, 223, 129, 200, 209, 193,
    197, 200, 201, 191, 65,  58,  112, 193, 54,  115, 59,  115, 129, 152, 115, 193, 157,
    115, 153, 112, 129, 107, 66,  193, 104, 62,  101, 66,  0};
static const uint8_t shape_icon[] = {
    65,  21,  45,  194, 21,  32,  26,  26,  32,  21,  45,  21,  129, 111, 21,  194, 125,
    21,  130, 26,  136, 32,  136, 45,  129, 136, 111, 194, 136, 125, 130, 130, 125, 136,
    111, 136, 129, 45,  136, 194, 32,  136, 26,  130, 21,  125, 21,  111, 65,  168, 98,
    200, 197, 98,  218, 118, 238, 139, 238, 168, 238, 197, 218, 218, 197, 238, 168, 238,
    139, 238, 118, 218, 98,  197, 98,  168, 98,  139, 118, 118, 139, 98,  168, 98,  65,
    97,  170, 195, 96,  151, 106, 133, 116, 116, 133, 106, 151, 96,  170, 97,  129, 171,
    73,  195, 145, 72,  121, 85,  98,  98,  85,  121, 72,  145, 73,  171, 0};
static const uint8_t stamp_icon[] = {
    65,  128, 18,  200, 147, 18,  161, 31,  174, 45,  174, 64,  174, 83,  161, 97,  147, 110, 128,
    110, 109, 110, 95,  97,  82,  83,  82,  64,  82,  45,  95,  31,  109, 18,  128, 18,  65,  106,
    93,  193, 107, 88,  112, 88,  129, 144, 88,  193, 149, 88,  150, 93,  129, 159, 139, 193, 160,
    144, 155, 144, 129, 101, 144, 193, 96,  144, 97,  139, 65,  32,  156, 194, 32,  145, 37,  141,
    41,  136, 52,  136, 129, 204, 136, 194, 215, 136, 219, 141, 224, 145, 224, 156, 129, 224, 167,
    194, 224, 178, 219, 183, 215, 187, 204, 187, 129, 52,  187, 194, 41,  187, 37,  183, 32,  178,
    32,  167, 65,  40,  211, 131, 216, 211, 216, 237, 40,  237, 0};

static const uint8_t *const tool_icons[TOOLS] = {pencil_icon, brush_icon, spray_icon,
                                                 fill_icon,   shape_icon, stamp_icon};
static const uint8_t tool_names[TOOLS] = {TEXT_PENCIL, TEXT_BRUSH, TEXT_SPRAY,
                                          TEXT_BUCKET, TEXT_SHAPE, TEXT_STAMP};

gfx_ink_t ink(uint32_t rgb)
{
    return (gfx_ink_t){gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb), 255};
}

void text(gfx_surface_t *s, int x, int y, const char *line, os_font_t font, gfx_align_t align,
          uint32_t colour)
{
    gfx_style_t style = {os_font(font), align, 0, ink(colour)};
    gfx_text_ellipsis(s, x, y, line, strlen(line), GFX_W - 24, &style);
}

const char *say_text(int id)
{
    return text_in(os_language(), (text_t)id);
}

static int options(int tool)
{
    return kinds[tool] ? kinds[tool] : tool == BUCKET ? 1 : 4;
}

/* --- The brush --- */

static int pixel_x(const paint_t *p)
{
    return (p->x + 128) >> 8;
}

static int pixel_y(const paint_t *p)
{
    return (p->y + 128) >> 8;
}

int32_t arrow_distance(int64_t t)
{
    int64_t d = 256, u = t - HOLD;
    if (u <= 0)
        return (int32_t)d;
    if (u < RAMP)
        return (int32_t)(d + SLOW * 256 * u / 1000000 +
                         (int64_t)(FAST - SLOW) * 256 * u * u / (2LL * RAMP * 1000000));
    d += SLOW * 256LL * RAMP / 1000000 + (FAST - SLOW) * 256LL * RAMP / 2000000;
    return (int32_t)(d + FAST * 256 * (u - RAMP) / 1000000);
}

static int32_t clamp(int32_t v, int32_t high)
{
    return v < 0 ? 0 : v > high ? high : v;
}

static void changed(paint_t *p, const box_t *b, int64_t now)
{
    box_join(&p->damage, b);
    p->touched = p->dirty = true;
    p->changed_at = now;
    save_stop(p);
}

static void roll(paint_t *p, int64_t now)
{
    os_tilt_t t;
    int64_t steps = (now - p->rolled) / TICK;
    p->rolled += steps * TICK;
    if (!os_tilt(&t))
        return;
    int lean[2] = {t.x - p->level.x, t.y - p->level.y};
    for (int axis = 0; axis < 2; axis++)
        lean[axis] = clamp(lean[axis] + LEAN_MAX, 2 * LEAN_MAX) - LEAN_MAX;
    for (int64_t i = 0; i < (steps < 25 ? steps : 25); i++) {
        for (int axis = 0; axis < 2; axis++) {
            int32_t *at = axis ? &p->y : &p->x, high = (axis ? GFX_H : GFX_W) * 256;
            int a = abs(lean[axis]) < DEAD ? 0 : lean[axis];
            p->speed[axis] += a * ROLL * 256 / 1000 * TICK / 1000000;
            p->speed[axis] -= p->speed[axis] / 64;
            *at += p->speed[axis] / (1000000 / TICK);
            if (*at < 0 || *at > high)
                p->speed[axis] = 0;
            *at = clamp(*at, high);
        }
    }
}

/* Moves the brush to where it is at `now`, and paints on the way while Space is down. */
static void advance(paint_t *p, int64_t now)
{
    for (int axis = 0; axis < 2; axis++) {
        if (!p->way[axis])
            continue;
        int32_t d = arrow_distance(now - p->pressed[axis]), *at = axis ? &p->y : &p->x;
        int32_t pixels = d / 256 - p->gone[axis] / 256;
        *at = clamp(*at + p->way[axis] * pixels * 256, (axis ? GFX_H : GFX_W) * 256);
        p->gone[axis] = d;
    }
    if (p->tilting)
        roll(p, now);
    if (!p->painting)
        return;
    int x = pixel_x(p), y = pixel_y(p);
    if (p->tool == SPRAY) {
        uint32_t r = sizes[SPRAY][p->size[SPRAY]];
        p->spray_debt += (uint32_t)((now - p->sprayed) * SPRAY_RATE * r * 65536 / 1000000);
        p->sprayed = now;
        box_t b = spray(p, x, y, p->spray_debt >> 16);
        p->spray_debt &= 0xFFFF;
        changed(p, &b, now);
    } else if ((p->tool == PENCIL || p->tool == BRUSH) && (x != p->last_x || y != p->last_y)) {
        box_t b = stroke(p, p->last_x, p->last_y, x, y);
        changed(p, &b, now);
    }
    p->last_x = (int16_t)x;
    p->last_y = (int16_t)y;
}

static void press_space(paint_t *p, int64_t now)
{
    int x = pixel_x(p), y = pixel_y(p);
    box_t b = {0};
    memcpy(p->canvas[!p->now_on], canvas(p), PIXELS);
    p->undo_ready = true;
    p->painting = true;
    p->last_x = p->anchor_x = (int16_t)x;
    p->last_y = p->anchor_y = (int16_t)y;
    p->sprayed = now;
    if (p->tool == PENCIL || p->tool == BRUSH)
        b = dot(p, x, y);
    else if (p->tool == SPRAY)
        b = spray(p, x, y, 6);
    else if (p->tool == BUCKET)
        b = bucket(p, x, y);
    else if (p->tool == STAMP)
        b = stamp(p, x, y);
    if (p->tool != SHAPE)
        changed(p, &b, now);
}

static void release_space(paint_t *p, int64_t now)
{
    if (!p->painting)
        return;
    p->painting = false;
    if (p->tool == SHAPE) {
        box_t b = shape(p, NULL, p->anchor_x, p->anchor_y, pixel_x(p), pixel_y(p));
        changed(p, &b, now);
    }
}

static void let_go(paint_t *p, int64_t now)
{
    advance(p, now);
    release_space(p, now);
    p->arrows = 0;
    p->way[0] = p->way[1] = 0;
}

static void arrow(paint_t *p, unsigned bit, os_key_kind_t kind, int64_t now)
{
    int axis = bit >= LEFT_BIT ? 0 : 1, way = bit == LEFT_BIT || bit == UP_BIT ? -1 : 1;
    unsigned other = axis ? (UP_BIT | DOWN_BIT) & ~bit : (LEFT_BIT | RIGHT_BIT) & ~bit;
    if (kind == OS_REPEAT)
        return;
    if (kind == OS_PRESS) {
        p->arrows |= (uint8_t)bit;
    } else {
        p->arrows &= (uint8_t)~bit;
        if (p->way[axis] != way)
            return;
        way = p->arrows & other ? -way : 0;
    }
    p->way[axis] = (int8_t)way;
    p->pressed[axis] = now;
    p->gone[axis] = 0;
    if (kind == OS_PRESS)
        advance(p, now);
    else
        p->gone[axis] = 256; /* The other arrow takes over without a jump. */
}

/* --- Screens --- */

void say(paint_t *p, uint8_t message, int64_t now)
{
    p->message = message;
    p->message_until = now + MESSAGE_FOR;
}

void start_drawing(paint_t *p, int64_t now)
{
    os_typing(false);
    p->screen = DRAW;
    p->full = true;
    p->bar_until = now + BAR_FOR;
    p->rolled = now;
}

void new_drawing(paint_t *p, int64_t now)
{
    load_stop(p);
    save_stop(p);
    memset(canvas(p), WHITE << 4 | WHITE, PIXELS);
    p->undo_ready = p->touched = p->dirty = false;
    p->problem = OS_OK;
    *p->name = 0;
    start_drawing(p, now);
}

static void choose_colour(paint_t *p, int colour, int64_t now)
{
    p->colour = (uint8_t)colour;
    p->bar_until = now + BAR_FOR;
}

static bool colour_key(paint_t *p, unsigned code, int64_t now)
{
    static const char extra[] = "!@#$%^";
    const char *at = code < 128 ? strchr(extra, (int)code) : NULL;
    if (code >= '1' && code <= '9')
        choose_colour(p, (int)code - '1', now);
    else if (code == '0')
        choose_colour(p, 9, now);
    else if (at && code)
        choose_colour(p, 10 + (int)(at - extra), now);
    else
        return false;
    return true;
}

static void undo(paint_t *p, int64_t now)
{
    if (!p->undo_ready || p->painting)
        return;
    p->now_on = !p->now_on;
    box_t all = {0, 0, GFX_W, GFX_H};
    changed(p, &all, now);
}

static void draw_key(paint_t *p, const os_key_t *key, int64_t now)
{
    unsigned code = key->code;
    if (code == OS_KEY_UP || code == OS_KEY_DOWN || code == OS_KEY_LEFT || code == OS_KEY_RIGHT) {
        static const uint8_t bits[] = {UP_BIT, DOWN_BIT, LEFT_BIT, RIGHT_BIT};
        arrow(p, bits[code - OS_KEY_UP], key->kind, now);
        return;
    }
    if (code == ' ') {
        if (key->kind == OS_PRESS && !p->painting)
            press_space(p, now);
        else if (key->kind == OS_RELEASE)
            release_space(p, now);
        return;
    }
    if (key->kind != OS_PRESS)
        return;
    if (code == OS_KEY_TAB || code == OS_KEY_ENTER) {
        let_go(p, now);
        p->screen = CHOOSE;
    } else if (code == OS_KEY_ESC) {
        let_go(p, now);
        p->screen = GALLERY;
        p->undo_ready = false;
        gallery_open(p);
    } else if (code == OS_KEY_BACKSPACE) {
        undo(p, now);
    } else if (code == 'g' || code == 'G') {
        p->tilting = !p->tilting && os_tilt(&p->level);
        p->speed[0] = p->speed[1] = 0;
        p->rolled = now;
    } else {
        colour_key(p, code, now);
    }
}

static void choose_key(paint_t *p, const os_key_t *key, int64_t now)
{
    unsigned code = key->code;
    int n = options(p->tool), s = p->size[p->tool];
    if (key->kind == OS_RELEASE)
        return;
    if (code == OS_KEY_LEFT && p->tool > 0)
        p->tool--;
    else if (code == OS_KEY_RIGHT && p->tool + 1 < TOOLS)
        p->tool++;
    else if (code == OS_KEY_UP && s + 1 < n)
        p->size[p->tool]++;
    else if (code == OS_KEY_DOWN && s > 0)
        p->size[p->tool]--;
    else if ((code == OS_KEY_TAB || code == OS_KEY_ENTER || code == OS_KEY_ESC) &&
             key->kind == OS_PRESS)
        start_drawing(p, now);
    else
        colour_key(p, code, now);
}

/* --- Drawing the drawing screen --- */

/* Copies the canvas into a box of the screen. */
static void show_canvas(paint_t *p, gfx_surface_t *s, const box_t *b)
{
    uint16_t colours[COLOURS];
    const uint8_t *c = canvas(p);
    for (int i = 0; i < COLOURS; i++)
        colours[i] = ink(palette[i]).value;
    for (int y = b->y0; y < b->y1; y++) {
        uint16_t *line = (uint16_t *)((uint8_t *)s->pixels + y * s->stride);
        for (int x = b->x0; x < b->x1; x++)
            line[x] = colours[pixel(c, x, y)];
        if (y == GFX_H - 1)
            memcpy(line + GFX_W + b->x0, line + b->x0, (size_t)(b->x1 - b->x0) * 2);
    }
    s->dirty_x0 = (int16_t)(b->x0 < s->dirty_x0 ? b->x0 : s->dirty_x0);
    s->dirty_x1 = (int16_t)(b->x1 > s->dirty_x1 ? b->x1 : s->dirty_x1);
}

static void round_box(gfx_surface_t *s, double x, double y, double w, double h, double r,
                      uint32_t colour)
{
    gfx_round(s, &(gfx_round_t){GFX_FX(x), GFX_FX(y), GFX_FX(w), GFX_FX(h), GFX_FX(r)},
              ink(colour));
}

static void tool_icon(gfx_surface_t *s, int tool, int cx, int cy, int size, uint32_t colour)
{
    gfx_icon(s, &(gfx_icon_t){tool_icons[tool]}, GFX_FX(cx), GFX_FX(cy), GFX_FX(size), ink(colour));
}

static void draw_bar(const paint_t *p, gfx_surface_t *s)
{
    bool extra = p->colour >= 10;
    gfx_rect(s, 0, STRIP_TOP, GFX_W, GFX_ROWS - STRIP_TOP, ink(NIGHT));
    for (int i = 0; i < (extra ? 6 : 10); i++) {
        int x = 8 + i * 19, colour = extra ? 10 + i : i;
        if (colour == p->colour) {
            round_box(s, x - 1, BAR_TOP, 18, 28, 5, WHITE_RGB);
            round_box(s, x + 1, BAR_TOP + 2, 14, 24, 3.6, palette[colour]);
            continue;
        }
        if (colour == 0)
            round_box(s, x - 1, 116, 18, 16, 4.2, RIM);
        round_box(s, x, 117, 16, 14, 3.6, palette[colour]);
    }
    tool_icon(s, p->tool, 211, 124, 15, WHITE_RGB);
    if (sizes[p->tool][0]) {
        char number[4];
        snprintf(number, sizeof number, "%d", sizes[p->tool][p->size[p->tool]]);
        text(s, 222, 129, number, OS_FONT_12_BOLD, GFX_LEFT, WHITE_RGB);
    }
}

static void draw_message(const paint_t *p, gfx_surface_t *s)
{
    gfx_rect(s, 0, STRIP_TOP, GFX_W, GFX_ROWS - STRIP_TOP, ink(NIGHT));
    text(s, 12, 129, say_text(p->message), OS_FONT_12_BOLD, GFX_LEFT, WHITE_RGB);
}

/* The point of the brush and how far it reaches, in 1/256 px. */
static void ring_place(const paint_t *p, int32_t *cx, int32_t *cy, int32_t *r)
{
    int x = pixel_x(p), y = pixel_y(p), size = sizes[p->tool][p->size[p->tool]];
    *cx = x * 256;
    *cy = y * 256;
    if (p->tool == PENCIL) {
        *cx = (x - size / 2) * 256 + size * 128;
        *cy = (y - size / 2) * 256 + size * 128;
    }
    *r = brush_radius(p);
    if (p->tool != PENCIL && p->tool != BRUSH && *r < 3 * 256)
        *r = 3 * 256;
}

static box_t ring_box(const paint_t *p)
{
    int32_t cx, cy, r;
    box_t b = {0};
    ring_place(p, &cx, &cy, &r);
    int reach = (r >> 8) + 5;
    box_add(&b, (cx >> 8) - reach, (cy >> 8) - reach, (cx >> 8) + reach, (cy >> 8) + reach);
    return b;
}

/* A ring of white and one of near black around what the tool reaches, so that it shows on every
 * colour, and a dot of the colour in the middle. */
static void draw_ring(const paint_t *p, gfx_surface_t *s)
{
    int32_t cx, cy, r;
    ring_place(p, &cx, &cy, &r);
    gfx_circle(s, cx, cy, 2 * 256, ink(palette[p->colour]));
    gfx_arc(s, cx, cy, r + 256, 512, 0, 65536, ink(WHITE_RGB));
    gfx_arc(s, cx, cy, r + 2 * 256 + 154, 307, 0, 65536, ink(DARK));
}

static bool near_bottom(const paint_t *p)
{
    int32_t cx, cy, r;
    ring_place(p, &cx, &cy, &r);
    return cy + r + 6 * 256 >= BAR_TOP * 256;
}

/* What the overlays look like now, so that a change can be noticed. */
static uint32_t strip_sign(const paint_t *p, int64_t now)
{
    if (near_bottom(p))
        return 0;
    if (now < p->message_until)
        return 1 | (uint32_t)p->message << 8;
    if (now < p->bar_until)
        return 2 | (uint32_t)p->colour << 8 | (uint32_t)p->tool << 12 |
               (uint32_t)p->size[p->tool] << 16;
    return 0;
}

static int64_t draw_drawing(paint_t *p, gfx_surface_t *s, int64_t now)
{
    box_t all = {0, 0, GFX_W, GFX_H}, ring = ring_box(p), preview = {0};
    uint32_t strip = strip_sign(p, now);
    if (p->full)
        p->damage = all;
    if (p->painting && p->tool == SHAPE) {
        box_add(&preview, p->anchor_x - 2, p->anchor_y - 2, p->anchor_x + 2, p->anchor_y + 2);
        box_add(&preview, pixel_x(p) - 2, pixel_y(p) - 2, pixel_x(p) + 2, pixel_y(p) + 2);
    }
    uint32_t ring_sign = (uint32_t)p->x ^ (uint32_t)p->y << 16 ^ (uint32_t)p->colour << 28;
    if (memcmp(&ring, &p->ring_at, sizeof ring) || ring_sign != p->ring_shown ||
        p->tool != p->ring_tool) {
        box_join(&p->damage, &ring);
        box_join(&p->damage, &p->ring_at);
    }
    if (memcmp(&preview, &p->preview_at, sizeof preview) || p->painting) {
        box_join(&p->damage, &preview);
        box_join(&p->damage, &p->preview_at);
    }
    if (strip != p->strip_shown)
        box_add(&p->damage, 0, BAR_TOP, GFX_W, GFX_H);
    if (!p->hint && p->hint_shown)
        box_add(&p->damage, 0, 20, GFX_W, 50);

    box_t d = p->damage;
    if (d.x0 < d.x1) {
        show_canvas(p, s, &d);
        gfx_surface_clip(s, &(gfx_rect_t){d.x0, d.y0, (int16_t)(d.x1 - d.x0),
                                          (int16_t)(d.y1 - d.y0 + (d.y1 == GFX_H))});
        if (p->painting && p->tool == SHAPE)
            shape(p, s, p->anchor_x, p->anchor_y, pixel_x(p), pixel_y(p));
        if (p->hint)
            text(s, GFX_W / 2, 40, say_text(TEXT_HINT), OS_FONT_14, GFX_CENTER, QUIET);
        if ((strip & 255) == 1)
            draw_message(p, s);
        else if ((strip & 255) == 2)
            draw_bar(p, s);
        draw_ring(p, s);
        gfx_surface_clip(s, NULL);
    }
    p->damage = (box_t){0};
    p->ring_at = ring;
    p->ring_shown = ring_sign;
    p->ring_tool = p->tool;
    p->preview_at = preview;
    p->strip_shown = strip;
    p->hint_shown = p->hint;
    p->full = false;

    int64_t next = OS_NEVER;
    if (p->way[0] || p->way[1] || p->tilting || (p->painting && p->tool == SPRAY))
        return now;
    if (now < p->bar_until && p->bar_until < next)
        next = p->bar_until;
    if (now < p->message_until && p->message_until < next)
        next = p->message_until;
    return next;
}

/* --- The tools --- */

static void draw_kind(gfx_surface_t *s, int tool, int kind, int cx, int cy, uint32_t colour)
{
    gfx_ink_t c = ink(colour);
    if (tool == STAMP) {
        /* Half size: every pixel stands for four of the stamp. */
        for (int y = -8; y < 8; y++)
            for (int x = -8; x < 8; x++)
                if (stamp_covers(kind, 4 * x + 2, 4 * y + 2))
                    gfx_rect(s, cx + x, cy + y, 1, 1, c);
    } else if (kind == LINE) {
        gfx_polyline(
            s, (gfx_point_t[]){{GFX_FX(cx - 6), GFX_FX(cy + 6)}, {GFX_FX(cx + 6), GFX_FX(cy - 6)}},
            2, GFX_FX(2.4), c);
    } else if (kind == RECTANGLE) {
        gfx_rect(s, cx - 7, cy - 6, 14, 12, c);
        gfx_rect(s, cx - 5, cy - 4, 10, 8, ink(NIGHT));
    } else {
        gfx_arc(s, GFX_FX(cx), GFX_FX(cy), GFX_FX(6), GFX_FX(2.2), 0, 65536, c);
    }
}

static void draw_choose(paint_t *p, gfx_surface_t *s)
{
    static const float dots[] = {2, 3.4f, 5, 7};
    box_t all = {0, 0, GFX_W, GFX_H};
    show_canvas(p, s, &all);
    gfx_rect(s, 0, 0, GFX_W, GFX_ROWS, (gfx_ink_t){ink(NIGHT).value, 150});
    round_box(s, 8, 30, 224, 76, 14, NIGHT);
    for (int i = 0; i < TOOLS; i++) {
        int x = 16 + i * 35;
        bool on = i == p->tool;
        round_box(s, x, 40, 32, 32, 8, on ? YELLOW : TILE);
        tool_icon(s, i, x + 16, 56, 20, on ? NIGHT : WHITE_RGB);
    }
    text(s, 18, 93, say_text(tool_names[p->tool]), OS_FONT_15_BOLD, GFX_LEFT, WHITE_RGB);
    int n = options(p->tool);
    for (int i = 0; i < n && n > 1; i++) {
        int cx = 142 + (i + 4 - n) * 22;
        uint32_t colour = i == p->size[p->tool] ? YELLOW : QUIET;
        if (kinds[p->tool])
            draw_kind(s, p->tool, i, cx, 88, colour);
        else
            gfx_circle(s, GFX_FX(cx), GFX_FX(88), (gfx_fx_t)(dots[i] * 256), ink(colour));
    }
    p->full = true;
}

/* --- The app --- */

static void open(void *app, int64_t now)
{
    paint_t *p = app;
    place_t place = {0};
    uint32_t free_kb, total_kb;
    p->tool = BRUSH;
    p->size[PENCIL] = 1;
    p->size[BRUSH] = 2;
    p->size[SPRAY] = 1;
    p->x = GFX_W / 2 * 256;
    p->y = GFX_H / 2 * 256;
    new_drawing(p, now);
    size_t got = os_load("place", &place, sizeof place);
    bool fine = got == sizeof place && place.version == PLACE_VERSION && place.tool < TOOLS &&
                place.colour < COLOURS && memchr(place.name, 0, sizeof place.name);
    for (int i = 0; fine && i < TOOLS; i++)
        fine = place.size[i] < options(i);
    p->hint = !fine || !place.hinted;
    if (fine) {
        p->tool = place.tool;
        p->colour = place.colour;
        memcpy(p->size, place.size, sizeof p->size);
        p->x = clamp(place.x, GFX_W) * 256;
        p->y = clamp(place.y, GFX_H) * 256;
    }
    char path[OS_PATH_MAX + 1];
    if (os_opened(path, sizeof path)) {
        p->opened = true;
        p->hint = false;
        p->failed = !load_path(p, path, LOAD_OPEN);
        /* Only gallery files are edited in place. Elsewhere the first edit
         * starts a fresh drawing, even if a file in the gallery has this name. */
        if (!p->failed && !strncmp(path, "/drawings/", 10) && !strchr(path + 10, '/') &&
            strlen(path + 10) <= OS_NAME_MAX)
            strcpy(p->name, path + 10);
    } else if (!os_space(&free_kb, &total_kb) && os_error() == OS_NO_CARD) {
        say(p, TEXT_NOT_KEPT, now);
    } else if (fine && *place.name) {
        repair(place.name);
        if (load_start(p, place.name, LOAD_OPEN))
            snprintf(p->name, sizeof p->name, "%s", place.name);
        else
            say(p, TEXT_NOT_OPENED, now);
    }
}

static void close(void *app)
{
    paint_t *p = app;
    place_t place = {PLACE_VERSION,       p->tool, p->colour, !p->hint, {0}, (int16_t)pixel_x(p),
                     (int16_t)pixel_y(p), ""};
    memcpy(place.size, p->size, sizeof place.size);
    bool opening = p->load.purpose == LOAD_OPEN;
    load_stop(p);
    gallery_close(p);
    if (p->opened && !p->touched)
        return;
    if (!opening && p->touched)
        save_now(p, 0);
    if (opening || !p->dirty)
        snprintf(place.name, sizeof place.name, "%s", p->name);
    os_save("place", &place, sizeof place);
}

/* A key comes with the moment it was pressed, which can be a little before the picture that was
 * drawn last. Time never goes back for the app. */
static int64_t steady(paint_t *p, int64_t now)
{
    p->seen = now > p->seen ? now : p->seen;
    return p->seen;
}

static void save_error(paint_t *p, int64_t now)
{
    say(p,
        p->problem == OS_NO_CARD ? TEXT_NOT_SAVED_CARD
        : p->problem == OS_FULL  ? TEXT_NOT_SAVED_FULL
                                 : TEXT_NOT_SAVED_YET,
        now);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    paint_t *p = app;
    now = steady(p, now);
    if (p->screen == GALLERY)
        return gallery_key(p, key, now);
    if (p->opened && p->screen == DRAW && key->kind == OS_PRESS && key->code == OS_KEY_ESC) {
        let_go(p, now);
        if (save_now(p, now))
            return false;
        save_error(p, now);
        return true;
    }
    if (p->failed || p->load.purpose == LOAD_OPEN)
        return true;
    if (key->kind == OS_PRESS)
        p->key_at = now;
    if (p->screen == CHOOSE) {
        choose_key(p, key, now);
        return true;
    }
    advance(p, now);
    if (key->kind == OS_PRESS)
        p->hint = false;
    draw_key(p, key, now);
    return true;
}

/* Saves a part when nobody did anything for a while, or goes on with a save that started. */
static void autosave(paint_t *p, int64_t now)
{
    int64_t quiet_since = p->changed_at > p->key_at ? p->changed_at : p->key_at;
    if (!p->dirty || p->painting || now < p->retry_at ||
        (!p->save.file && now < quiet_since + SAVE_AFTER))
        return;
    save_step(p, now);
    if (p->problem && (*p->name || p->problem != OS_NO_CARD))
        save_error(p, now);
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    paint_t *p = app;
    now = steady(p, now);
    if (p->screen == GALLERY)
        return gallery_draw(p, s, now);
    if (p->load.purpose == LOAD_OPEN) {
        bool ok;
        if (!load_step(p, &ok))
            return now;
        p->load.purpose = LOAD_NONE;
        if (ok) {
            p->now_on = !p->now_on;
            p->undo_ready = p->touched = p->dirty = false;
            start_drawing(p, now);
            if (p->opened && !*p->name)
                say(p, TEXT_OPENED_COPY, now);
        } else if (p->opened) {
            p->failed = true;
        } else {
            new_drawing(p, now);
            say(p, TEXT_NOT_OPENED, now);
        }
    }
    if (p->failed) {
        gfx_rect(s, 0, 0, GFX_W, GFX_ROWS, ink(NIGHT));
        text(s, GFX_W / 2, 72, say_text(p->load.refused ? TEXT_REFUSED : TEXT_OPEN_FAILED),
             OS_FONT_14, GFX_CENTER, WHITE_RGB);
        return OS_NEVER;
    }
    if (p->screen == CHOOSE) {
        draw_choose(p, s);
        return OS_NEVER;
    }
    advance(p, now);
    autosave(p, now);
    int64_t next = draw_drawing(p, s, now);
    if (p->save.file)
        return now;
    if (p->dirty && !p->painting) {
        int64_t quiet_since = p->changed_at > p->key_at ? p->changed_at : p->key_at;
        int64_t at = p->problem ? p->retry_at : quiet_since + SAVE_AFTER;
        next = at < next ? at : next;
    }
    return next;
}

const os_app_t app_paint = {SUMIOS_API, sizeof(paint_t), open, close, key, draw};
