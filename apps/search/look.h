/* What it looks like: a lighthouse at night. Its light is the selection: it falls on the question,
 * on the row that is chosen, and sweeps while an answer is awaited. */
#pragma once
#include "asking.h"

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
enum { LAMP_X = 27, LAMP_Y = 38, FIELD_X = 46, SCREEN_W = 240, SCREEN_H = 135, HORIZON = 98 };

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
static void rock(gfx_surface_t *s)
{
    circle(s, LAMP_X + 2, 124, 26, ROCK);
    circle(s, LAMP_X - 25, 132, 20, ROCK);
    circle(s, LAMP_X + 28, 137, 14, ROCK);
}
static void tower(gfx_surface_t *s, bool on)
{
    double x = LAMP_X;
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
    int room = 232 - FIELD_X - (caret ? 5 : 0);
    while (caret && *t && width(t, Medium) > room)
        do
            t++;
        while ((*t & 0xc0) == 0x80);
    int w = fit(FIELD_X, LAMP_Y + 6, t, Medium, c, room);
    if (caret)
        fill(s, FIELD_X + w + 2, LAMP_Y - 10, 2, 20, c);
    return w;
}
static void scrollbar(gfx_surface_t *s, int x, int y, int room, int scroll, int total)
{
    /* A list that kept its place has room below it. */
    total = total < room + scroll ? room + scroll : total;
    if (total <= room)
        return;
    int size = room * room / total;
    size = size < 8 ? 8 : size;
    fill(s, x, y + (room - size) * scroll / (total - room), 2, size, FOG);
}
static void draw_start(gfx_surface_t *s, const search_t *a)
{
    enum { TOP = 71, HIGH = 21, VISIBLE = 3 };
    int n = *a->query ? 0 : a->recents, first = first_row(a->at, n, VISIBLE);
    bool field = a->at < 0;
    clear(s, NIGHT);
    if (!n) {
        water(s, HORIZON);
        waves(s, 0);
    }
    rock(s); /* The light falls in front of it. */
    if (field)
        beam(s, LAMP_Y, 9, LAMP_Y, 21, 240, LIGHT);
    else {
        int y = TOP + (a->at - first) * HIGH;
        const gfx_point_t p[] = {{FX(LAMP_X + 6), FX(LAMP_Y - 8)}, {FX(58), FX(y)}, {FX(240), FX(y)},
                                 {FX(240), FX(y + HIGH)}, {FX(58), FX(y + HIGH)},
                                 {FX(LAMP_X + 6), FX(LAMP_Y + 9)}};
        gfx_polygon(s, p, 6, ink(LIGHT));
    }
    tower(s, true);
    if (*a->query)
        question(s, a->query, LIT, true);
    else {
        if (field)
            fill(s, FIELD_X, LAMP_Y - 10, 2, 20, LIT);
        fit(FIELD_X + 5, LAMP_Y + 6, T(ASK), Medium, field ? LIT_QUIET : MIST, 184);
    }
    for (int i = first; i < n && i < first + VISIBLE; i++)
        fit(62, TOP + (i - first) * HIGH + 16, a->recent[i], Row, i == a->at ? LIT : MIST, 170);
    scrollbar(s, 237, TOP, VISIBLE * HIGH, first * HIGH, n * HIGH);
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
    rock(s);
    tower(s, true);
    fill(s, 40, 10, 200, 20, NIGHT);
    fit(FIELD_X, 25, asked, Medium, TOWER, 186);
}
static void words(gfx_surface_t *s, const char *what, const char *hint)
{
    L(62, 88, what, Medium, TOWER);
    fit(62, 108, hint, Small, MIST, 170);
}
static void draw_nothing(gfx_surface_t *s, const char *asked)
{
    clear(s, NIGHT);
    beam(s, LAMP_Y, 9, LAMP_Y, 21, 240, LIGHT);
    rock(s);
    tower(s, true);
    question(s, asked, LIT, true);
    words(s, T(NOTHING), T(OTHER_WORDS));
}
static void draw_offline(gfx_surface_t *s, const char *asked)
{
    clear(s, NIGHT);
    rock(s);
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
    rock(s);
    tower(s, true);
    fit(FIELD_X, LAMP_Y + 6, asked, Medium, LIT, 118);
    char hint[96];
    snprintf(hint, sizeof hint, "%s: %s", mwmbl.name, T(LATER));
    words(s, T(REFUSED), hint);
}
static void draw_failed(gfx_surface_t *s, const char *asked)
{
    clear(s, NIGHT);
    beam(s, LAMP_Y, 9, LAMP_Y, 21, 240, DARK);
    rock(s);
    tower(s, true);
    question(s, asked, TOWER, false);
    words(s, T(FAILED), T(AGAIN));
}

/* ---- Results ---- */

enum { BAR = 25, LEFT = 14, LIST_ROOM = SCREEN_H - BAR };

/* Broken at spaces, a longer word where the line ends. Returns the number of lines. The last one
 * of `most` ends with an ellipsis when there is more. */
static int lines(gfx_surface_t *s, int x, int y, const char *t, os_font_t f, unsigned c, int room,
                 int most, int step_y)
{
    const gfx_style_t st = {os_font(f), GFX_LEFT, 0, ink(c)};
    int n = 0;
    for (; *t && n < most; n++, y += step_y) {
        size_t all = strlen(t), k = gfx_text_fit(os_font(f), t, all, 0, room);
        if (k < all && n == most - 1) {
            fit(x, y, t, f, c, room);
            return most;
        }
        size_t cut = k;
        while (k < all && cut && t[cut] != ' ')
            cut--;
        cut = cut ? cut : k ? k : (size_t)(next_char(t) - t);
        if (y > 0 && y < SCREEN_H + step_y)
            gfx_text(s, x, y, t, cut, &st);
        t += cut + (t[cut] == ' ');
    }
    return n;
}
/* A host as `room` pixels hold it. Its end says whose it is, so the beginning goes. */
static const char *host_in(char out[TITLE_SIZE + 4], const char *host, os_font_t f, int room)
{
    static const char dots[] = "\u2026";
    if (width(host, f) <= room)
        return host;
    room -= width(dots, f);
    while (*host && width(host, f) > room)
        host = next_char(host);
    snprintf(out, TITLE_SIZE + 4, "%s%s", dots, host);
    return out;
}
static int fit_host(gfx_surface_t *s, int x, int y, const char *host, os_font_t f, unsigned c,
                    int room)
{
    char cut[TITLE_SIZE + 4];
    return fit(x, y, host_in(cut, host, f, room), f, c, room);
}
static void lit_row(gfx_surface_t *s, int y, int h)
{
    const gfx_point_t p[] = {{FX(0), FX(y + h / 2.0 - 5)}, {FX(11), FX(y)}, {FX(240), FX(y)},
                             {FX(240), FX(y + h)}, {FX(11), FX(y + h)}, {FX(0), FX(y + h / 2.0 + 5)}};
    gfx_polygon(s, p, 6, ink(LIGHT));
}
/* Where a row lies in the list. */
static int row_top(const search_t *a, int i)
{
    return i < 0 ? 0 : (a->summarized ? SUMMARY : 0) + i * HIT_ROW;
}
static int list_height(const search_t *a)
{
    return row_top(a, a->count);
}
static void choose(search_t *a, int dir)
{
    int at = a->at + dir;
    if (at < (a->summarized ? -1 : 0) || at >= a->count)
        return;
    a->at = at;
    int top = row_top(a, at), end = top + (at < 0 ? SUMMARY : HIT_ROW);
    a->scroll = top < a->scroll ? top : end > a->scroll + LIST_ROOM ? end - LIST_ROOM : a->scroll;
}
static void draw_list(gfx_surface_t *s, const search_t *a)
{
    clear(s, NIGHT);
    for (int i = a->summarized ? -1 : 0; i < a->count; i++) {
        int y = BAR + row_top(a, i) - a->scroll, h = i < 0 ? SUMMARY : HIT_ROW;
        bool on = i == a->at;
        if (y + h <= BAR || y >= SCREEN_H)
            continue;
        if (on)
            lit_row(s, y, h);
        unsigned c = on ? LIT : TOWER, q = on ? LIT_QUIET : MIST;
        if (i < 0) {
            int w = width(wikipedia.name, Caption);
            fit(LEFT, y + 16, a->summary.title, SmallB, c, 206 - w);
            R(230, y + 16, wikipedia.name, Caption, q);
            lines(s, LEFT, y + 32, a->summary.about, Caption, q, 216, 2, 15);
        } else {
            char domain[TITLE_SIZE];
            domain_of(domain, sizeof domain, a->hits[i].url);
            if (a->hits[i].title[0])
                fit(LEFT, y + 16, a->hits[i].title, SmallB, c, 218);
            else
                fit_host(s, LEFT, y + 16, domain, SmallB, c, 218);
            /* The domain says most about a result, so the description gets what is left,
             * and nothing when that is only a word. */
            int w = fit_host(s, LEFT, y + 31, domain, CaptionB, on ? LIT : LIGHT, 214);
            if (w < 135)
                fit(LEFT + w + 7, y + 31, a->hits[i].about, Caption, q, 207 - w);
        }
    }
    fill(s, 0, 0, 240, BAR, SEA);
    int w = width(mwmbl.name, Caption);
    fit(LEFT, 17, a->asked, SmallB, TOWER, 206 - w);
    R(230, 17, mwmbl.name, Caption, MIST);
    scrollbar(s, 237, BAR, LIST_ROOM, a->scroll, list_height(a));
}

/* ---- One result ---- */

enum {
    QUIET = 4, /* The modules around a code that stay white. */
    CELL = 2,  /* The fewest pixels of a module that a phone can read. */
    HINT_TOP = 118,
};

static bool encode(qr_t *q, const char *url)
{
    size_t n = strlen(url);
    for (int v = 1; v <= QR_VERSION_MAX; v++)
        if (qr_bits(url, n, v) <= qr_room(v, QR_L))
            return qr_encode(q, url, n, v, QR_L, -1);
    return false;
}
static void draw_modules(gfx_surface_t *s, const qr_t *q, int x, int y, int cell)
{
    for (int j = 0; j < q->size; j++)
        for (int i = 0; i < q->size; i++)
            if (qr_dark(q, i, j))
                fill(s, x + i * cell, y + j * cell, cell, cell, 0);
}
static void draw_code(gfx_surface_t *s, const search_t *a)
{
    /* The two largest versions have less white above and below, up to the edge of the screen. */
    int cell = SCREEN_H / (a->qr.size + 2 * QUIET);
    cell = cell < CELL ? CELL : cell;
    int w = a->qr.size * cell;
    clear(s, WHITE);
    draw_modules(s, &a->qr, (SCREEN_W - w) / 2, (SCREEN_H - w) / 2, cell);
}
/* The width of the white panel at the right, 0 without a code or when it is too large to stand
 * beside the text. */
static int panel(const search_t *a)
{
    int w = (a->qr.size + 2 * QUIET) * CELL;
    if (!a->coded || w > HINT_TOP)
        return 0;
    int hint = width(T(ENLARGE), Caption) + 12;
    return w > hint ? w : hint;
}
/* Draws the text of the open result and returns its height. */
static int draw_text(gfx_surface_t *s, const search_t *a)
{
    enum { X = 12, ALL = 1000 };
    const hit_t *h = &a->hits[a->at < 0 ? 0 : a->at];
    int room = SCREEN_W - panel(a) - X - 10, y = 20 - a->down;
    char domain[TITLE_SIZE];
    domain_of(domain, sizeof domain, h->url);
    const char *title = a->at < 0 ? a->summary.title : h->title[0] ? h->title : domain;
    y += 17 * lines(s, X, y, title, RowB, TOWER, room, ALL, 17);
    int left = room;
    if (a->coded && !panel(a)) { /* The code is only on the whole screen. */
        R(X + room, y, T(SHOW_CODE), Caption, MIST);
        left -= width(T(SHOW_CODE), Caption) + 10;
    }
    fit_host(s, X, y, a->at < 0 ? wikipedia.name : domain, CaptionB, LIGHT, left);
    y += 18;
    y += 15 * lines(s, X, y, a->at < 0 ? a->summary.about : h->about, Caption, MIST, room, ALL, 15);
    if (!a->coded) {
        char url[ADDRESS + 8];
        tidy(url, ADDRESS, a->at < 0 ? a->summary.url : h->url);
        if (a->at < 0 ? a->summary.cut : h->cut)
            strcat(url, "\u2026");
        y += 4;
        y += 15 * lines(s, X, y, url, Caption, LIGHT, room, ALL, 15);
    }
    return y + a->down - 15 + 3; /* Below the last line. */
}
static void draw_hit(gfx_surface_t *s, search_t *a)
{
    int side = panel(a);
    clear(s, NIGHT);
    int height = draw_text(s, a), most = height > SCREEN_H ? height - SCREEN_H : 0;
    if (a->down > most) { /* The last key went beyond the end. */
        a->down = most;
        clear(s, NIGHT);
        draw_text(s, a);
    }
    scrollbar(s, SCREEN_W - side - 4, 0, SCREEN_H, a->down, height);
    if (!side)
        return;
    int w = a->qr.size * CELL, y = (SCREEN_H - w) / 2, last = HINT_TOP - QUIET * CELL - w;
    fill(s, SCREEN_W - side, 0, side, SCREEN_H + 1, WHITE);
    draw_modules(s, &a->qr, SCREEN_W - side + (side - w) / 2, y < last ? y : last, CELL);
    C(SCREEN_W - side / 2, 128, T(ENLARGE), Caption, 0x5b6468);
}
