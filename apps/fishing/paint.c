/* The screens. Each one is drawn whole by one function; when only a part changed, the same function
 * draws into a clip around it. */
#include <stdio.h>
#include <string.h>

#include "fishing.h"

typedef struct {
    uint32_t sky, sun, far, sea, deep, ink, foam, line, shadow, dark, dim, accent;
} palette_t;

static const palette_t palettes[] = {
    [DAY] = {0xBFE4EE, 0xFFF8E0, 0x8FC1B0, 0x17707E, 0x0F5966, 0x0D2E38, 0xE8F7F1, 0x0D2E38,
             0x0F5966, 0x093F49, 0xA9D9DB, 0xA3311E},
    [EVENING] = {0xFFC7A1, 0xFFF1CF, 0xE29A84, 0x0F5563, 0x0B3D4A, 0x0D2E38, 0xE8F7F1, 0x0D2E38,
                 0x0B3D4A, 0x06262F, 0x9CC3C4, 0x8A2415},
    [NIGHT] = {0x111A3D, 0xF7EBC4, 0x0B1230, 0x060B22, 0x03071A, 0xE6E9FF, 0xE6E9FF, 0x7C86B8,
               0x121A38, 0x0B1230, 0x8C93B8, 0xFF9B85},
};

enum {
    RED = 0xE93B27,
    DEEP_RED = 0x8E1409,
    WARN = 0xCF2C19,
    WHITE = 0xFFFFFF,
    GLOW = 0xB6FF5C,
    ALBUM_DIM = 0xA9D0CF,
    PX = 25600, /* 100 units of 1 px. */
};

enum {
    REDRAW = 33333, /* Waiting and winding in are drawn 30 times a second. */
    WAVE = 2600000, /* One bob of the float. */
    RINGS = 3 * WAVE,
    RISE = 400000, /* The caught fish comes out of the water. */
    BIG_BASE = 21,
    BIG_SCALE = 593, /* 44 px from 19, in 1/256. */
    BIG_TRACK = -8,  /* Large letters stand closer. */
};

static const tenth_t hills[] = {P(0, -9),   P(30, -15),  P(62, -8),   P(96, -12),
                                P(140, -5), P(180, -13), P(214, -18), P(240, -12)};
static const tenth_t rod_rest[] = {P(0, 0), P(-46, -56), P(-82, -106), P(-94, -130)};
static const tenth_t rod_bent[] = {P(0, 0), P(-2, 4), P(-6, 15), P(-14, 34)};
static const tenth_t flight[] = {P(-6, 96),  P(40, 44),  P(104, 17),
                                 P(168, 22), P(206, 46), P(222, 96)};
static const tenth_t hanging[] = {P(104, -4), P(98, 18), P(104, 40), P(112, 66)};
static const tenth_t reel_slack[] = {P(84, -4), P(100, 40), P(126, 74)};
static const tenth_t float_top[] = {P(0, -13), P(6, -6), P(7, 0), P(-7, 0), P(-6, -6)};
static const tenth_t float_bottom[] = {P(-7, 0), P(7, 0), P(6, 4), P(-6, 4)};
static const tenth_t float_stick[] = {P(0, -24), P(0, -8)};
static const tenth_t stars[] = {P(20, 44),  P(60, 10),  P(92, 30), P(130, 14),
                                P(150, 36), P(226, 12), P(40, 28)};

static uint16_t rgb(uint32_t c)
{
    return gfx_rgb((uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c);
}

static gfx_ink_t ink(uint32_t c)
{
    return (gfx_ink_t){rgb(c), 255};
}

static gfx_ink_t faint(uint32_t c, int alpha)
{
    return (gfx_ink_t){rgb(c), (uint8_t)alpha};
}

/* From `a` at 0 to `b` at 1000. */
static uint32_t mix(uint32_t a, uint32_t b, int t)
{
    uint32_t out = 0;
    for (int shift = 0; shift < 24; shift += 8)
        out |=
            ((a >> shift & 255) * (uint32_t)(1000 - t) + (b >> shift & 255) * (uint32_t)t + 500) /
                1000
            << shift;
    return out;
}

static const char *say(text_t id)
{
    return text_in(os_language(), id);
}

static const palette_t *palette(const game_t *g)
{
    return &palettes[g->hour];
}

static int text(gfx_surface_t *s, int x, int y, const char *t, os_font_t font, uint32_t colour,
                gfx_align_t align, int room)
{
    gfx_style_t style = {os_font(font), align, 0, ink(colour)};
    return room > 0 ? gfx_text_ellipsis(s, x, y, t, strlen(t), room, &style) : 0;
}

static void round_rect(gfx_surface_t *s, gfx_fx_t x, gfx_fx_t y, gfx_fx_t w, gfx_fx_t h, gfx_fx_t r,
                       gfx_ink_t ink)
{
    gfx_round(s, &(gfx_round_t){x, y, w, h, r}, ink);
}

static gfx_rect_t join(gfx_rect_t a, gfx_rect_t b)
{
    if (a.w <= 0 || a.h <= 0)
        return b;
    if (b.w <= 0 || b.h <= 0)
        return a;
    int x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
    int x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
    int y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
    return (gfx_rect_t){(int16_t)x0, (int16_t)y0, (int16_t)(x1 - x0), (int16_t)(y1 - y0)};
}

/* Around the points, `margin` px more on every side. */
static gfx_rect_t box_of(const gfx_point_t *p, int n, int margin)
{
    gfx_fx_t x0 = p[0].x, x1 = p[0].x, y0 = p[0].y, y1 = p[0].y;
    for (int i = 1; i < n; i++) {
        x0 = p[i].x < x0 ? p[i].x : x0;
        x1 = p[i].x > x1 ? p[i].x : x1;
        y0 = p[i].y < y0 ? p[i].y : y0;
        y1 = p[i].y > y1 ? p[i].y : y1;
    }
    return (gfx_rect_t){(int16_t)((x0 >> 8) - margin), (int16_t)((y0 >> 8) - margin),
                        (int16_t)(((x1 - x0) >> 8) + 2 * margin + 2),
                        (int16_t)(((y1 - y0) >> 8) + 2 * margin + 2)};
}

/* --- What every scene by the water has --- */

static void bank(gfx_surface_t *s, const palette_t *pal, int y)
{
    dot_t d[8], out[SHAPE_MAX];
    int n = shape_smooth(d, shape_dots(hills, 8, 0, d), false, 5, out);
    out[n++] = (dot_t){240000, 0};
    out[n++] = (dot_t){0, 0};
    frame_t f = frame_at(0, GFX_FX(y), PX, 0);
    shape_fill(s, &f, out, n, ink(pal->far));
}

/* Lines of light on the water under the sun. */
static void glints(gfx_surface_t *s, int cx, int y, uint32_t colour, int rows, int w0, int alpha)
{
    for (int i = 0; i < rows; i++) {
        gfx_fx_t w = w0 * 256 * (100 - 13 * i) / 100 * (i % 2 ? 55 : 100) / 100;
        round_rect(s, cx * 256 - w / 2 + (i % 2 ? 5 * 256 : 0), (y + 5 + i * 7) * 256, w, 614, 307,
                   faint(colour, alpha));
    }
}

/* A sun low enough goes down behind the hills. */
static void sky(gfx_surface_t *s, const game_t *g, int horizon, int sun_x, int sun_y, int sun_r)
{
    const palette_t *pal = palette(g);
    bool behind = sun_y + sun_r > horizon;
    gfx_clear(s, rgb(pal->sky));
    for (int pass = 0; pass < 2; pass++) {
        if (sun_r && behind == !pass)
            gfx_circle(s, GFX_FX(sun_x), GFX_FX(sun_y), GFX_FX(sun_r), ink(pal->sun));
        if (!pass)
            bank(s, pal, horizon);
    }
    for (int i = 0; g->hour == NIGHT && i < 7; i++)
        gfx_circle(s, stars[i].x * 256 / 10, stars[i].y * 256 / 10, 230, ink(pal->foam));
    gfx_rect(s, 0, horizon, GFX_W, GFX_ROWS - horizon, ink(pal->sea));
}

/* The float: red above, white below, a thin stick with a tip. At night the tip glows. */
static void bob(gfx_surface_t *s, const game_t *g, gfx_fx_t x, gfx_fx_t y, int32_t size,
                int32_t turn, bool glow)
{
    frame_t f = frame_at(x, y, size, turn);
    dot_t d[SHAPE_MAX], out[SHAPE_MAX];
    shape_line(s, &f, d, shape_dots(float_stick, 2, 0, d), shape_length(&f, 2000),
               ink(palette(g)->line));
    int n = shape_smooth(d, shape_dots(float_top, 5, 0, d), true, 4, out);
    shape_fill(s, &f, out, n, ink(RED));
    shape_fill(s, &f, d, shape_dots(float_bottom, 4, 0, d), ink(WHITE));
    gfx_point_t tip = shape_point(&f, (dot_t){0, -25000});
    gfx_circle(s, tip.x, tip.y, shape_length(&f, 2600), ink(RED));
    if (glow) {
        gfx_circle(s, tip.x, tip.y, shape_length(&f, 3910), faint(GLOW, 70));
        gfx_circle(s, tip.x, tip.y, shape_length(&f, 2520), ink(GLOW));
    }
}

static void ellipse(gfx_surface_t *s, gfx_fx_t x, gfx_fx_t y, gfx_fx_t r, gfx_ink_t ink)
{
    gfx_point_t p[41];
    for (int i = 0; i <= 40; i++) {
        int32_t a = i * 65536 / 40;
        p[i] = (gfx_point_t){x + (gfx_fx_t)((int64_t)r * shape_sin(a + 16384) / ONE),
                             y + (gfx_fx_t)((int64_t)r * 26 / 100 * shape_sin(a) / ONE)};
    }
    gfx_polyline(s, p, 41, 410, ink);
}

static void note(gfx_surface_t *s, const game_t *g, uint32_t colour, int room)
{
    if (g->note != NO_NOTE)
        text(s, 12, 125, say((text_t)g->note), OS_FONT_12, colour, GFX_LEFT, room);
}

/* --- Casting --- */

static const char *cast_title(const game_t *g)
{
    return say(g->sensor ? TEXT_SWING : TEXT_HOLD);
}

static const char *cast_line(const game_t *g)
{
    return say(g->sensor ? TEXT_LET_GO : TEXT_LET_GO_IN_TIME);
}

/* How far the rod stands to the right, so that its line hangs clear of long words. */
static int aside(const game_t *g)
{
    const char *title = cast_title(g), *line = cast_line(g);
    int a = gfx_text_width(os_font(OS_FONT_19_BOLD), title, strlen(title), 0) - 130;
    int b = gfx_text_width(os_font(OS_FONT_14), line, strlen(line), 0) - 128;
    return a > b ? a > 0 ? a : 0 : b > 0 ? b : 0;
}

/* The rod turns around its handle, below the right edge, and bends at the tip. */
static int rod(const game_t *g, gfx_point_t *out)
{
    dot_t d[4], bent[4], line[SHAPE_MAX];
    shape_dots(rod_rest, 4, 0, d);
    shape_dots(rod_bent, 4, 0, bent);
    for (int i = 0; i < 4; i++)
        d[i] = (dot_t){d[i].x + bent[i].x * g->bend / 1000, d[i].y + bent[i].y * g->bend / 1000};
    int n = shape_smooth(d, 4, false, 10, line);
    frame_t f = frame_at(GFX_FX(252 + aside(g)), GFX_FX(140), PX, g->rod);
    for (int i = 0; i < n; i++)
        out[i] = shape_point(&f, line[i]);
    return n;
}

static gfx_rect_t rod_box(const game_t *g)
{
    gfx_point_t p[SHAPE_MAX];
    int n = rod(g, p);
    gfx_point_t tip = p[n - 1];
    /* The line and the float hang from the tip. */
    p[n++] = (gfx_point_t){tip.x - GFX_FX(18), tip.y + GFX_FX(58)};
    return box_of(p, n, 4);
}

static void draw_cast(game_t *g, gfx_surface_t *s, int64_t now)
{
    (void)now;
    const palette_t *pal = palette(g);
    sky(s, g, 78, 62, 78, 24);
    glints(s, 62, 78, pal->sun, 5, 44, 255);
    gfx_point_t p[SHAPE_MAX];
    int n = rod(g, p);
    for (int i = 0; i + 1 < n; i++)
        gfx_polyline(s, &p[i], 2, (52 - 38 * i / n) * 256 / 10, ink(pal->line));
    gfx_point_t tip = p[n - 1];
    gfx_point_t line[] = {
        tip, {tip.x - GFX_FX(8), tip.y + GFX_FX(14)}, {tip.x - GFX_FX(11), tip.y + GFX_FX(34)}};
    dot_t d[3], out[SHAPE_MAX];
    for (int i = 0; i < 3; i++)
        d[i] = (dot_t){line[i].x * 1000 / 256, line[i].y * 1000 / 256};
    frame_t f = frame_at(0, 0, PX, 0);
    shape_line(s, &f, out, shape_smooth(d, 3, false, 6, out), 256, ink(pal->line));
    bob(s, g, tip.x - GFX_FX(11), tip.y + GFX_FX(50), PX * 8 / 10, 0, false);
    text(s, 12, 25, cast_title(g), OS_FONT_19_BOLD, pal->ink, GFX_LEFT, 216);
    text(s, 12, 43, cast_line(g), OS_FONT_14, pal->ink, GFX_LEFT, 216);
    note(s, g, pal->foam, 216);
}

/* --- The flight --- */

static void draw_fly(game_t *g, gfx_surface_t *s, int64_t now)
{
    const palette_t *pal = palette(g);
    sky(s, g, 104, 0, 0, 0);
    glints(s, 120, 104, pal->far, 3, 70, 150);
    int64_t time = flight_time(g->metres), x = (now - g->shown_at) * 1000 / time;
    x = x < 0 ? 0 : x > 1000 ? 1000 : x;
    int64_t done = 1000 - (1000 - x) * (1000 - x) / 1000;
    /* The count is full before the float lands, so a new record is seen. */
    int metres = (int)(g->metres * (done < 900 ? done : 900) / 900);

    char number[8];
    snprintf(number, sizeof number, "%d", metres);
    gfx_number_style_t style = {GFX_FX(84), GFX_CENTER, true, ink(pal->ink)};
    gfx_fx_t w = gfx_number(s, GFX_FX(120), GFX_FX(92), number, &style);
    text(s, 120 + (w / 2 >> 8) + 6, 92, say(TEXT_M), OS_FONT_19_BOLD, pal->ink, GFX_LEFT, 60);

    dot_t d[6], out[SHAPE_MAX];
    int n = shape_smooth(d, shape_dots(flight, 6, 0, d), false, 10, out);
    int end = (int)(done * (n - 1) / 1000) + 1;
    frame_t f = frame_at(0, 0, PX, 0);
    shape_line(s, &f, out, end, 333, ink(pal->line));
    gfx_point_t at = shape_point(&f, out[end - 1]);
    bob(s, g, at.x + GFX_FX(6), at.y + GFX_FX(10), PX * 8 / 10, -344, false);

    char line[48];
    if (metres > g->best_before)
        snprintf(line, sizeof line, "%s", say(TEXT_NEW_RECORD));
    else
        text_record(os_language(), line, sizeof line, g->best_before);
    if (g->best_before || metres > 0)
        text(s, 12, 125, line, OS_FONT_12, pal->foam, GFX_LEFT, 216);
}

/* --- Waiting --- */

static int16_t float_dy(const game_t *g, int64_t now)
{
    int32_t angle = (int32_t)((now - g->splash_at) % WAVE * 65536 / WAVE);
    return (int16_t)(shape_sin(angle) * 307 / ONE + fish_dip(&g->fish, now) * 5 * 256 / 1000);
}

/* Where the shadow is, its width and how much of it shows, 0 to 1000. */
static void shadow_at(const game_t *g, int64_t now, gfx_fx_t *x, gfx_fx_t *y, gfx_fx_t *w,
                      int *shown)
{
    const fish_t *f = &g->fish;
    int64_t t = (now - f->near_at) * 1000 / NEAR_TIME;
    t = t < 0 ? 0 : t > 1000 ? 1000 : t;
    int64_t done = 1000 - (1000 - t) * (1000 - t) / 1000;
    *w = GFX_FX(kinds[f->kind].width) * (58 + 28 * fish_size(f) / 1000) / 45;
    gfx_fx_t end = f->from_left ? GFX_FX(106) - *w : GFX_FX(136);
    gfx_fx_t start = f->from_left ? -*w : GFX_FX(240);
    *x = start + (gfx_fx_t)((end - start) * done / 1000);
    *y = GFX_FX(113) + (gfx_fx_t)(GFX_FX(8) * (1000 - done) / 1000);
    *shown = (int)(now >= f->near_at ? done : 0);
}

static gfx_rect_t shadow_box(const game_t *g, int64_t now)
{
    gfx_fx_t x, y, w;
    int shown;
    shadow_at(g, now, &x, &y, &w, &shown);
    if (!shown)
        return (gfx_rect_t){0, 0, 0, 0};
    return (gfx_rect_t){(int16_t)((x - w / 10) >> 8), (int16_t)((y - w * 4 / 10) >> 8),
                        (int16_t)((w * 12 / 10 >> 8) + 2), (int16_t)((w * 8 / 10 >> 8) + 2)};
}

static void draw_wait(game_t *g, gfx_surface_t *s, int64_t now)
{
    const palette_t *pal = palette(g);
    bool night = g->hour == NIGHT;
    sky(s, g, 52, 188, night ? 26 : 30, night ? 12 : 13);
    glints(s, 188, 52, pal->sun, night ? 4 : 3, 26, night ? 190 : 200);
    gfx_fx_t dy = float_dy(g, now);

    dot_t d[4], out[SHAPE_MAX];
    shape_dots(hanging, 4, 0, d);
    d[3].y += dy * 1000 / 256;
    frame_t f = frame_at(0, 0, PX, 0);
    shape_line(s, &f, out, shape_smooth(d, 4, false, 8, out), 256, ink(pal->line));

    gfx_fx_t x, y, w;
    int shown;
    shadow_at(g, now, &x, &y, &w, &shown);
    if (shown)
        kind_draw(s, g->fish.kind, x, y, w, mix(pal->sea, pal->shadow, shown), 0,
                  g->fish.from_left);

    int32_t grown = (int32_t)((now - g->splash_at) % RINGS * 1000 / RINGS);
    for (int i = 0; i < 3; i++) {
        int r = 4 + 48 * ((grown + i * 333) % 1000) / 1000;
        ellipse(s, GFX_FX(112), GFX_FX(84) + dy, GFX_FX(r), faint(pal->foam, (52 - r) * 4));
    }
    bob(s, g, GFX_FX(112), GFX_FX(84) + dy, PX * 115 / 100, 0, night);

    char metres[16];
    text_metres(os_language(), metres, sizeof metres, g->metres);
    if (night)
        text(s, 228, 125, metres, OS_FONT_12, pal->foam, GFX_RIGHT, 60);
    else
        text(s, 12, 25, metres, OS_FONT_15_BOLD, pal->ink, GFX_LEFT, 216);
    if (g->note != NO_NOTE || !night)
        text(s, 12, 125, say(g->note == NO_NOTE ? TEXT_QUIET : (text_t)g->note), OS_FONT_12,
             pal->foam, GFX_LEFT, night ? 150 : 216);
}

/* --- The bite --- */

static int level(const game_t *g, int x, int y)
{
    if (x < 0 || y < 0 || x >= BIG_W || y >= BIG_H)
        return 0;
    uint8_t two = g->letters[y * (BIG_W / 2) + x / 2];
    return x & 1 ? two >> 4 : two & 15;
}

/* The fonts end at 19 px. Larger letters are drawn at 19 px, enlarged and made sharp again. */
static void big_text(game_t *g, gfx_surface_t *s, int cx, int base, const char *t, uint32_t colour)
{
    const gfx_font_t *font = os_font(OS_FONT_19_BOLD);
    size_t len = strlen(t);
    int w = gfx_text_width(font, t, len, BIG_TRACK);
    if (w > BIG_W - 4) {
        text(s, cx, base, t, OS_FONT_19_BOLD, colour, GFX_CENTER, 216);
        return;
    }
    gfx_surface_t small;
    memset(g->letters, 0, sizeof g->letters);
    gfx_surface_init(&small, g->letters, BIG_W, BIG_H, GFX_WHITE4);
    gfx_text(&small, 2, BIG_BASE, t, len, &(gfx_style_t){font, GFX_LEFT, BIG_TRACK, {15, 255}});

    int scale = 216 * 256 / w < BIG_SCALE ? 216 * 256 / w : BIG_SCALE;
    int out_w = (w + 4) * scale / 256, x0 = cx - out_w / 2, top = base - BIG_BASE * scale / 256;
    uint8_t cover[GFX_W];
    for (int r = 0; r < BIG_H * scale / 256; r++) {
        /* The middle of the pixel in the small letters, in 1/256 of their pixels. */
        int sy = (2 * r + 1) * 128 * 256 / scale - 128, y = sy >> 8, fy = sy & 255;
        for (int c = 0; c < out_w; c++) {
            int sx = (2 * c + 1) * 128 * 256 / scale - 128, x = sx >> 8, fx = sx & 255;
            int up = level(g, x, y) * (256 - fx) + level(g, x + 1, y) * fx;
            int down = level(g, x, y + 1) * (256 - fx) + level(g, x + 1, y + 1) * fx;
            int v = (up * (256 - fy) + down * fy) * 17 / 65536;
            v = (v - 128) * 3 + 128;
            cover[c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
        gfx_blend_row(s, x0, top + r, out_w, cover, ink(colour));
    }
}

static void draw_bite(game_t *g, gfx_surface_t *s, int64_t now)
{
    (void)now;
    const int rings[3][2] = {{26, 255}, {48, 150}, {74, 80}};
    const int drops[5][3] = {{-25, 20, 30}, {-14, 32, 22}, {15, 30, 26}, {27, 17, 20}, {0, 38, 18}};
    gfx_clear(s, rgb(RED));
    gfx_rect(s, 0, 96, GFX_W, GFX_ROWS - 96, ink(DEEP_RED));
    for (int i = 0; i < 3; i++)
        ellipse(s, GFX_FX(120), GFX_FX(97), GFX_FX(rings[i][0]), faint(WHITE, rings[i][1]));
    for (int i = 0; i < 5; i++)
        gfx_circle(s, GFX_FX(120 + drops[i][0]), GFX_FX(97) - drops[i][1] * 42 * 256 / 100,
                   drops[i][2] * 256 / 10, ink(WHITE));
    gfx_polyline(s, (gfx_point_t[]){{GFX_FX(120), GFX_FX(104)}, {GFX_FX(120), GFX_FX(90)}}, 2, 614,
                 ink(WHITE));
    gfx_circle(s, GFX_FX(120), GFX_FX(88), 819, ink(WHITE));
    big_text(g, s, 120, 56, say(TEXT_STRIKE), WHITE);
    text(s, 120, 125, say(g->sensor ? TEXT_STRIKE_HOW : TEXT_STRIKE_KEYS), OS_FONT_14_BOLD, WHITE,
         GFX_CENTER, 216);
}

/* --- Winding in --- */

static void draw_reel(game_t *g, gfx_surface_t *s, int64_t now)
{
    const palette_t *pal = palette(g);
    gfx_clear(s, rgb(pal->deep));
    gfx_rect(s, 0, 0, GFX_W, 14, ink(pal->sky));
    gfx_point_t wave[63] = {{0, GFX_FX(14)}};
    for (int i = 0; i <= 60; i++)
        wave[i + 1] =
            (gfx_point_t){GFX_FX(4 * i), GFX_FX(14) + 563 * shape_sin(i * 4 * 94819 / 100) / ONE};
    wave[62] = (gfx_point_t){GFX_FX(240), GFX_FX(14)};
    gfx_polygon(s, wave, 63, ink(pal->sky));
    round_rect(s, GFX_FX(176), GFX_FX(34), GFX_FX(44), GFX_FX(2), GFX_FX(1), ink(pal->sea));
    round_rect(s, GFX_FX(126), GFX_FX(50), GFX_FX(26), GFX_FX(2), GFX_FX(1), ink(pal->sea));

    /* The line is straight and red well before it breaks. */
    int strain = g->shown.strain * 10 / 7 < 1000 ? g->shown.strain * 10 / 7 : 1000;
    int pull = g->shown.pull;
    gfx_fx_t w = GFX_FX(118) * kinds[g->kind].width / 45, y = GFX_FX(86) - GFX_FX(6) * pull / 1000;
    int32_t turn = 34 + (241 - 34) * pull / 1000;
    gfx_point_t mouth = kind_mouth(g->kind, GFX_FX(140), y, w, turn);
    dot_t d[4], slack[3], out[SHAPE_MAX];
    shape_dots(reel_slack, 3, 0, slack);
    d[0] = (dot_t){slack[0].x - 24000 * strain / 1000, slack[0].y};
    d[3] = (dot_t){mouth.x * 1000 / 256, mouth.y * 1000 / 256};
    for (int i = 1; i < 3; i++) {
        dot_t straight = {d[0].x + (d[3].x - d[0].x) * i / 3, d[0].y + (d[3].y - d[0].y) * i / 3};
        d[i] = (dot_t){slack[i].x + (straight.x - slack[i].x) * strain / 1000,
                       slack[i].y + (straight.y - slack[i].y) * strain / 1000};
    }
    frame_t f = frame_at(0, 0, PX, 0);
    shape_line(s, &f, out, shape_smooth(d, 4, false, 8, out), 384 + 384 * strain / 1000,
               ink(mix(pal->foam, RED, strain)));
    kind_draw(s, g->kind, GFX_FX(140), y, w, pal->dark, turn, false);

    char number[12];
    snprintf(number, sizeof number, "%d", (int)((g->reel.left + 999) / 1000));
    gfx_number_style_t style = {GFX_FX(60), GFX_LEFT, true, ink(pal->foam)};
    gfx_fx_t nw = gfx_number(s, GFX_FX(12), GFX_FX(82), number, &style);
    text(s, 12 + (nw >> 8) + 5, 82, say(TEXT_M), OS_FONT_17_BOLD, pal->foam, GFX_LEFT, 40);

    bool keys = !g->sensor;
    if (g->shown.bar) {
        gfx_rect(s, 0, 104, GFX_W, GFX_ROWS - 104, ink(WARN));
        int used = text(s, 12, 125, say(TEXT_GIVE), OS_FONT_19_BOLD, WHITE, GFX_LEFT, 150);
        text(s, 228, 125, say(keys ? TEXT_GIVE_KEYS : TEXT_GIVE_HOW), OS_FONT_14, WHITE, GFX_RIGHT,
             216 - used - 12);
    } else {
        int used = text(s, 12, 124, say(TEXT_WIND), OS_FONT_15_BOLD, pal->foam, GFX_LEFT, 150);
        text(s, 20 + used, 124, say(keys ? TEXT_WIND_KEYS : TEXT_WIND_HOW), OS_FONT_14, pal->dim,
             GFX_LEFT, 208 - used);
    }
    (void)now;
}

/* --- Caught --- */

static void draw_caught(game_t *g, gfx_surface_t *s, int64_t now)
{
    const palette_t *pal = palette(g);
    const kind_t *k = &kinds[g->kind];
    gfx_clear(s, rgb(pal->sky));
    int64_t t = (now - g->shown_at) * 1000 / RISE;
    t = t < 0 ? 0 : t > 1000 ? 1000 : t;
    /* As large as it fits between 18 and 86 px. */
    int top, bottom;
    kind_extent(g->kind, &top, &bottom);
    gfx_fx_t w = GFX_FX(212) * k->width / 45;
    w = w * (bottom - top) / 1000 > GFX_FX(68) ? GFX_FX(68) * 1000 / (bottom - top) : w;
    gfx_fx_t y = GFX_FX(52) - (top + bottom) * w / 2000 +
                 (gfx_fx_t)(GFX_FX(90) * (1000 - t) * (1000 - t) / 1000000);
    kind_draw(s, g->kind, (GFX_FX(240) - w) / 2, y, w, FULL, 0, false);
    gfx_rect(s, 0, 124, GFX_W, GFX_ROWS - 124, ink(pal->sea));
    if (t < 1000)
        return;

    const char *lang = os_language();
    char length[16], weight[24], verdict[48];
    text_cm(lang, length, sizeof length, g->cm);
    uint32_t grams = kind_grams(g->kind, g->cm);
    if (grams >= 1000)
        text_kg(lang, weight, sizeof weight, (int)((grams + 50) / 1000),
                (int)((grams + 50) / 100 % 10));
    else
        text_g(lang, weight, sizeof weight, (int)((grams + 5) / 10 * 10));
    if (g->verdict == SHORTER)
        text_best(lang, verdict, sizeof verdict, g->record.longest[g->kind]);
    else
        snprintf(verdict, sizeof verdict, "%s",
                 say(g->verdict == FIRST ? TEXT_FIRST : TEXT_NEW_RECORD));
    int right = text(s, 228, 104, length, OS_FONT_19_BOLD, pal->ink, GFX_RIGHT, 100);
    text(s, 12, 104, say(k->name), OS_FONT_19_BOLD, pal->ink, GFX_LEFT, 208 - right);
    right = text(s, 228, 119, weight, OS_FONT_12, pal->ink, GFX_RIGHT, 100);
    text(s, 12, 119, verdict, OS_FONT_12, g->verdict == SHORTER ? pal->ink : pal->accent, GFX_LEFT,
         208 - right);
}

/* --- My fish --- */

static void draw_album(game_t *g, gfx_surface_t *s, int64_t now)
{
    (void)now;
    const palette_t *pal = &palettes[EVENING];
    const char *lang = os_language();
    char line[48];
    gfx_clear(s, rgb(pal->sea));
    int got = 0;
    for (int k = 0; k < KINDS; k++)
        got += g->record.count[k] > 0;
    text_of(lang, line, sizeof line, got, KINDS);
    int right = text(s, 228, 24, line, OS_FONT_12, ALBUM_DIM, GFX_RIGHT, 100);
    text(s, 12, 24, say(TEXT_MY_FISH), OS_FONT_19_BOLD, pal->foam, GFX_LEFT, 208 - right);

    for (int i = 0; i < 8 && g->top * 4 + i < KINDS; i++) {
        int k = g->top * 4 + i, x = 8 + 57 * (i % 4), y = 34 + 33 * (i / 4);
        if (k == g->chosen)
            round_rect(s, GFX_FX(x - 1), GFX_FX(y - 1), GFX_FX(55), GFX_FX(32), GFX_FX(8),
                       ink(pal->sky));
        int w = kinds[k].width;
        kind_draw(s, k, GFX_FX(x) + GFX_FX(53 - w) / 2, GFX_FX(y + 15 + kinds[k].lower), GFX_FX(w),
                  g->record.count[k] ? FULL : pal->deep, 0, false);
    }

    int k = g->chosen, count = g->record.count[k];
    right = 0;
    if (count) {
        text_cm(lang, line, sizeof line, g->record.longest[k]);
        right = text(s, 228, 120, line, OS_FONT_15_BOLD, pal->foam, GFX_RIGHT, 100) + 8;
    }
    int used =
        text(s, 12, 120, say(kinds[k].name), OS_FONT_19_BOLD, pal->foam, GFX_LEFT, 216 - right);
    if (count)
        text_caught(lang, line, sizeof line, count);
    else
        snprintf(line, sizeof line, "%s", say(TEXT_NOT_YET));
    text(s, 20 + used, 120, line, OS_FONT_14, ALBUM_DIM, GFX_LEFT, 208 - used - right);
}

/* --- What changed --- */

static void draw_in(game_t *g, gfx_surface_t *s, int64_t now, gfx_rect_t r,
                    void (*draw)(game_t *, gfx_surface_t *, int64_t))
{
    if (r.w <= 0 || r.h <= 0)
        return;
    gfx_surface_clip(s, &r);
    draw(g, s, now);
    gfx_surface_clip(s, NULL);
}

static const gfx_rect_t whole = {0, 0, GFX_W, GFX_ROWS};

static int64_t paint_cast(game_t *g, gfx_surface_t *s, int64_t now, bool fresh)
{
    shown_t *was = &g->shown;
    gfx_rect_t box = rod_box(g);
    if (fresh)
        draw_cast(g, s, now);
    else if (was->rod != g->rod || was->bend != g->bend)
        draw_in(g, s, now, join(was->box, box), draw_cast);
    was->rod = g->rod;
    was->bend = g->bend;
    was->box = box;
    return g->holding || g->sensor ? now + (g->holding ? 0 : REDRAW) : OS_NEVER;
}

static int64_t paint_wait(game_t *g, gfx_surface_t *s, int64_t now, bool fresh)
{
    shown_t *was = &g->shown;
    phase_t phase = fish_phase(&g->fish, now);
    bool bite = phase == BITE || phase == GONE;
    if (bite) {
        if (fresh || !was->bar)
            draw_bite(g, s, now);
        was->bar = true;
        /* Nothing moves, but the sensor is read every frame for the jerk. */
        return g->sensor ? now : OS_NEVER;
    }
    gfx_fx_t x, y, w;
    int shown;
    shadow_at(g, now, &x, &y, &w, &shown);
    gfx_rect_t box = shadow_box(g, now);
    int16_t dy = (int16_t)(float_dy(g, now) / 16);
    int16_t rings = (int16_t)((now - g->splash_at) % RINGS * 96 / RINGS);
    if (fresh || was->bar) {
        draw_wait(g, s, now);
    } else {
        gfx_rect_t r = {0, 0, 0, 0};
        if (dy != was->dy || rings != was->rings)
            r = (gfx_rect_t){58, 0, 110, 100};
        if (shown != was->shadow || memcmp(&box, &was->box, sizeof box))
            r = join(r, join(box, was->box));
        draw_in(g, s, now, r, draw_wait);
    }
    was->bar = false;
    was->dy = dy;
    was->rings = rings;
    was->shadow = (uint16_t)shown;
    was->box = box;
    return now + REDRAW;
}

static int64_t paint_reel(game_t *g, gfx_surface_t *s, int64_t now, bool fresh)
{
    shown_t *was = &g->shown;
    int16_t metres = (int16_t)((g->reel.left + 999) / 1000);
    int16_t strain = (int16_t)(g->reel.strain / 25 * 25);
    int16_t pull = (int16_t)(reel_pulling(&g->reel, now) / 25 * 25);
    bool bar = g->reel.strain >= STRAINED;
    gfx_rect_t r = fresh || bar != was->bar ? whole : (gfx_rect_t){0, 0, 0, 0};
    if (metres != was->metres)
        r = join(r, (gfx_rect_t){0, 30, 112, 62});
    if (strain != was->strain || pull != was->pull)
        r = join(r, (gfx_rect_t){56, 0, 184, 104});
    was->metres = metres;
    was->strain = strain;
    was->pull = pull;
    was->bar = bar;
    draw_in(g, s, now, r, draw_reel);
    return now + REDRAW;
}

int64_t paint(game_t *g, gfx_surface_t *s, int64_t now)
{
    shown_t *was = &g->shown;
    bool fresh = was->screen != g->screen || was->keys != !g->sensor || was->note != g->note ||
                 was->hour != g->hour;
    was->screen = g->screen;
    was->keys = !g->sensor;
    was->note = g->note;
    was->hour = g->hour;
    switch (g->screen) {
    case CAST:
        return paint_cast(g, s, now, fresh);
    case FLY:
        draw_fly(g, s, now);
        return now;
    case WAIT:
        return paint_wait(g, s, now, fresh);
    case REEL:
        return paint_reel(g, s, now, fresh);
    case CAUGHT:
        if (fresh || now < g->shown_at + RISE + REDRAW)
            draw_caught(g, s, now);
        return now < g->shown_at + RISE + REDRAW ? now : OS_NEVER;
    case ALBUM:
        if (fresh || was->chosen != g->chosen)
            draw_album(g, s, now);
        was->chosen = g->chosen;
        return OS_NEVER;
    default:
        return OS_NEVER;
    }
}
