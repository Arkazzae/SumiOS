/* What it looks like: a lighthouse at night. Its light is the selection: it falls on the question,
 * on the row that is chosen, and sweeps while an answer is awaited. */
#pragma once
#include "../common/ui.h"
#include "../qr/qr.h"

enum {
    NIGHT = 0x0b2130,
    SEA = 0x123a49,
    WAVE = 0x2b6273,
    ROCK = 0x06151f,
    TOWER = 0xeef2ef,
    BANDS = 0xc94a33,
    LIGHT = 0xffe39a,
    GLOW = 0xfff6da,
    LIT = 0x1d1a10,       /* Text in the light, */
    LIT_QUIET = 0x5f5227, /* and its second rank. */
    MIST = 0x9db7c1,
    FOG = 0x5d7985,
    DARK = 0x33505d,
};
enum { LAMP_X = 27, LAMP_Y = 38, FIELD = 46, SCREEN_W = 240, SCREEN_H = 135, HORIZON = 98 };

typedef struct {
    const char *title, *domain, *about;
} hit_t;

static void beam(gfx_surface_t *s, double y0, double h0, double y1, double h1, double x1,
                 unsigned c)
{
    const gfx_point_t p[] = {{FX(LAMP_X + 6), FX(y0 - h0)},
                             {FX(x1), FX(y1 - h1)},
                             {FX(x1), FX(y1 + h1)},
                             {FX(LAMP_X + 6), FX(y0 + h0)}};
    gfx_polygon(s, p, 4, ink(c));
}
static void water(gfx_surface_t *s, int from)
{
    fill(s, 0, from, SCREEN_W, SCREEN_H + 1 - from, SEA);
}
static void waves(gfx_surface_t *s, int64_t t)
{
    static const uint8_t at[][3] = {{70, 107, 20}, {150, 104, 14}, {206, 111, 24}, {104, 122, 26},
                                    {176, 126, 18}, {58, 130, 14}, {222, 128, 12}};
    int drift = (int)(t / 90000 % 8);
    drift = drift > 4 ? 8 - drift : drift;
    for (unsigned i = 0; i < sizeof at / sizeof *at; i++)
        box(s, at[i][0] + (i & 1 ? drift : -drift), at[i][1], at[i][2], 2, 1, WAVE);
}
static void tower(gfx_surface_t *s, bool on)
{
    double x = LAMP_X;
    circle(s, x + 2, 124, 26, ROCK);
    circle(s, x - 25, 132, 20, ROCK);
    circle(s, x + 28, 137, 14, ROCK);
    const gfx_point_t body[] = {
        {FX(x - 6.5), FX(50)}, {FX(x + 6.5), FX(50)}, {FX(x + 10.5), FX(104)}, {FX(x - 10.5), FX(104)}};
    gfx_polygon(s, body, 4, ink(TOWER));
    for (int i = 0; i < 2; i++) {
        double y = 61 + 22 * i, w = 6.5 + (y - 50) * 4 / 54, v = 6.5 + (y - 39) * 4 / 54;
        const gfx_point_t band[] = {
            {FX(x - w), FX(y)}, {FX(x + w), FX(y)}, {FX(x + v), FX(y + 11)}, {FX(x - v), FX(y + 11)}};
        gfx_polygon(s, band, 4, ink(BANDS));
    }
    box(s, x - 9.5, 47, 19, 3.5, 1, TOWER);
    box(s, x - 6, 29, 12, 18, 1, on ? GLOW : DARK);
    fill(s, (int)x - 1, 29, 1, 18, on ? 0xe0b850 : ROCK);
    tri(s, x - 8, 30, x + 8, 30, x, 20, BANDS);
    box(s, x - 0.75, 15, 1.5, 6, 0.5, TOWER);
}
static int question(gfx_surface_t *s, const char *t, unsigned c, bool caret)
{
    int room = 232 - FIELD - (caret ? 5 : 0);
    while (caret && *t && width(t, Medium) > room)
        do
            t++;
        while ((*t & 0xc0) == 0x80);
    int w = fit(FIELD, LAMP_Y + 6, t, Medium, c, room);
    if (caret)
        fill(s, FIELD + w + 2, LAMP_Y - 10, 2, 20, c);
    return w;
}
static void draw_start(gfx_surface_t *s, const char *typed, const char *const *recent, int n,
                       int at)
{
    enum { TOP = 71, HIGH = 21 };
    clear(s, NIGHT);
    if (!n) {
        water(s, HORIZON);
        waves(s, 0);
    }
    if (at < 0)
        beam(s, LAMP_Y, 9, LAMP_Y, 21, 240, LIGHT);
    else {
        int y = TOP + at * HIGH;
        const gfx_point_t p[] = {{FX(LAMP_X + 6), FX(LAMP_Y - 8)}, {FX(58), FX(y)}, {FX(240), FX(y)},
                                 {FX(240), FX(y + HIGH)}, {FX(58), FX(y + HIGH)},
                                 {FX(LAMP_X + 6), FX(LAMP_Y + 9)}};
        gfx_polygon(s, p, 6, ink(LIGHT));
    }
    tower(s, true);
    if (*typed)
        question(s, typed, at < 0 ? LIT : TOWER, at < 0);
    else {
        if (at < 0)
            fill(s, FIELD, LAMP_Y - 10, 2, 20, LIT);
        fit(FIELD + 5, LAMP_Y + 6, T(ASK), Medium, at < 0 ? LIT_QUIET : MIST, 184);
    }
    for (int i = 0; i < n; i++)
        fit(62, TOP + i * HIGH + 16, recent[i], Row, i == at ? LIT : MIST, 170);
}
static void draw_waiting(gfx_surface_t *s, const char *asked, int64_t t)
{
    enum { ROUND = 2400000 };
    int at = (int)(t % ROUND / 1000), half = ROUND / 2000;
    double u = (double)(at < half ? at : 2 * half - at) / half, y = 58 + 62 * u * u * (3 - 2 * u);
    clear(s, NIGHT);
    water(s, HORIZON);
    waves(s, t);
    beam(s, LAMP_Y, 8, y, 24, 240, LIGHT);
    tower(s, true);
    fill(s, 40, 10, 200, 20, NIGHT);
    fit(FIELD, 25, asked, Medium, TOWER, 186);
}
static void words(gfx_surface_t *s, const char *what, const char *hint)
{
    L(62, 88, what, Medium, TOWER);
    L(62, 108, hint, Small, MIST);
}
static void draw_nothing(gfx_surface_t *s, const char *asked)
{
    clear(s, NIGHT);
    beam(s, LAMP_Y, 9, LAMP_Y, 21, 240, LIGHT);
    tower(s, true);
    question(s, asked, LIT, true);
    words(s, T(NOTHING), T(OTHER_WORDS));
}
static void draw_offline(gfx_surface_t *s, const char *asked)
{
    clear(s, NIGHT);
    tower(s, false);
    question(s, asked, MIST, false);
    words(s, T(OFFLINE), T(CHECK));
}
static void draw_refused(gfx_surface_t *s, const char *asked)
{
    clear(s, NIGHT);
    beam(s, LAMP_Y, 9, LAMP_Y, 21, 240, LIGHT);
    static const uint8_t puff[][3] = {{196, 24, 17}, {222, 30, 22}, {182, 42, 14}, {204, 48, 18}, {232, 54, 18}};
    for (unsigned i = 0; i < sizeof puff / sizeof *puff; i++)
        circle(s, puff[i][0], puff[i][1], puff[i][2], FOG);
    tower(s, true);
    fit(FIELD, LAMP_Y + 6, asked, Medium, LIT, 118);
    words(s, T(REFUSED), T(LATER));
}
static void draw_failed(gfx_surface_t *s, const char *asked)
{
    clear(s, NIGHT);
    beam(s, LAMP_Y, 9, LAMP_Y, 21, 240, DARK);
    tower(s, true);
    question(s, asked, TOWER, false);
    words(s, T(FAILED), T(AGAIN));
}

/* ---- Results ---- */

enum { BAR = 25, HIT = 37, SUMMARY = 55 };
static int lines(gfx_surface_t *s, int x, int y, const char *t, os_font_t f, unsigned c, int room,
                 int most, int step_y)
{
    int n = 0;
    while (*t && n < most) {
        size_t all = strlen(t), k = gfx_text_fit(os_font(f), t, all, 0, room);
        if (k < all && n == most - 1) {
            fit(x, y, t, f, c, room);
            return n + 1;
        }
        size_t cut = k;
        if (k < all)
            while (cut && t[cut] != ' ')
                cut--;
        cut = cut ? cut : k ? k : 1;
        gfx_style_t st = {os_font(f), GFX_LEFT, 0, ink(c)};
        if (s)
            gfx_text(s, x, y, t, cut, &st);
        t += cut + (t[cut] == ' ');
        y += step_y;
        n++;
    }
    return n;
}
static void lit_row(gfx_surface_t *s, int y, int h)
{
    const gfx_point_t p[] = {{FX(0), FX(y + h / 2.0 - 5)}, {FX(11), FX(y)}, {FX(240), FX(y)},
                             {FX(240), FX(y + h)}, {FX(11), FX(y + h)}, {FX(0), FX(y + h / 2.0 + 5)}};
    gfx_polygon(s, p, 6, ink(LIGHT));
}
static void draw_results(gfx_surface_t *s, const char *asked, const char *source,
                         const char *name, const char *summary, const hit_t *hit, int n, int at)
{
    int top = summary ? SUMMARY : 0, total = top + n * HIT, room = SCREEN_H - BAR;
    int y0 = at < 0 ? 0 : top + at * HIT, h0 = at < 0 ? SUMMARY : HIT;
    int scroll = y0 + h0 > room ? y0 + h0 - room : 0;
    clear(s, NIGHT);
    for (int i = summary ? -1 : 0; i < n; i++) {
        int y = BAR + (i < 0 ? 0 : top + i * HIT) - scroll, h = i < 0 ? SUMMARY : HIT;
        bool on = i == at;
        if (y + h <= BAR || y >= SCREEN_H)
            continue;
        if (on)
            lit_row(s, y, h);
        unsigned c = on ? LIT : TOWER, q = on ? LIT_QUIET : MIST;
        if (i < 0) {
            int w = width("Wikipedia", Caption);
            fit(14, y + 16, name, SmallB, c, 206 - w);
            R(230, y + 16, "Wikipedia", Caption, q);
            lines(s, 14, y + 32, summary, Caption, q, 216, 2, 15);
        } else {
            fit(14, y + 16, hit[i].title, SmallB, c, 218);
            /* The domain says most about a result, so the description gets what is left,
             * and nothing when that is only a word. */
            int w = fit(14, y + 31, hit[i].domain, CaptionB, on ? LIT : LIGHT, 214);
            if (w < 135)
                fit(14 + w + 7, y + 31, hit[i].about, Caption, q, 207 - w);
        }
    }
    fill(s, 0, 0, 240, BAR, SEA);
    int w = width(source, Caption);
    fit(14, 17, asked, SmallB, TOWER, 206 - w);
    R(230, 17, source, Caption, MIST);
    if (total > room) {
        int size = room * room / total;
        fill(s, 237, BAR + scroll * room / total, 2, size, FOG);
    }
}
static void draw_hit(gfx_surface_t *s, const hit_t *hit, const char *url, qr_t *qr, bool big)
{
    int version_room = 0;
    clear(s, NIGHT);
    if (!qr_encode(qr, url, strlen(url), 0, QR_L, -1)) {
        for (int v = 1; v <= QR_VERSION_MAX; v++)
            if (qr_encode(qr, url, strlen(url), v, QR_L, -1)) {
                version_room = v;
                break;
            }
    }
    (void)version_room;
    int cell = big ? 127 / qr->size : 2, w = qr->size * cell, side = big ? 240 : w + 16;
    int x = big ? (240 - w) / 2 : 240 - side + 8, y = (135 - w) / 2;
    fill(s, 240 - side, 0, side, 136, WHITE);
    for (int j = 0; j < qr->size; j++)
        for (int i = 0; i < qr->size; i++)
            if (qr_dark(qr, i, j))
                fill(s, x + i * cell, y + j * cell, cell, cell, 0);
    if (big)
        return;
    C(240 - side / 2, 128, T(ENLARGE), Caption, 0x5b6468);
    int room = 240 - side - 22;
    int n = lines(s, 12, 20, hit->title, RowB, TOWER, room, 3, 17), b = 20 + n * 17;
    fit(12, b, hit->domain, CaptionB, LIGHT, room);
    lines(s, 12, b + 18, hit->about, Caption, MIST, room, (135 - b - 18) / 15 + 1, 15);
}
