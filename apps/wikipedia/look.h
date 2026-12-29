/* What it looks like: Wikipedia's colours on white paper and a shelf of encyclopedia volumes. */
#pragma once
#include "find.h"

enum {
    PAPER = 0xffffff,
    INK = 0x202122,
    GREY = 0x54595d,
    RULE = 0xc8ccd1,
    SHADE = 0xeaecf0,
    LINK = 0x3366cc,
    PALE = 0xdce6fa, /* Second rank of text on LINK. */
    DEEP = 0x2a4b8d,
    BAND = 0x9db8e8,
    LOST = 0xa2a9b1,
    RED = 0xb32424,
};
enum {
    VOLUMES = 12,
    SHELF = 88,
    PULLED = 12,
    SLIDE = 200000,
    ROW = 31,
    RECENT_ROW = 23,
    LIST = 41,
    FOOTER = 119,
    BOTTOM = 135,
};

static void style_text(gfx_surface_t *s, int x, int y, const char *t, os_font_t f, unsigned c,
                       int room)
{
    char clean[2 * TITLE_SIZE];
    fit(x, y, tidy(clean, sizeof clean, t), f, c, room);
}

/* A piece that runs along a line while an answer is awaited. */
static void runner(gfx_surface_t *s, int x, int y, int w, int h, unsigned ground, int64_t since)
{
    enum { LENGTH = 48, ROUND = 1200 };
    int at = (int)(since / 1000 % ROUND) * (w + LENGTH) / ROUND - LENGTH;
    int from = at < 0 ? 0 : at, to = at + LENGTH > w ? w : at + LENGTH;
    fill(s, x, y, w, h, ground);
    if (to > from)
        fill(s, x + from, y, to - from, h, DEEP);
}
static void scrollbar(gfx_surface_t *s, int y, int h, int first, int rows, int total)
{
    if (total <= rows)
        return;
    int size = h * rows / total;
    size = size < 8 ? 8 : size;
    fill(s, 237, y + (h - size) * first / (total - rows), 2, size, LOST);
}

/* ---- The shelf ---- */

static const uint16_t *labels(const wiki_t *a)
{
    static const uint16_t latin[VOLUMES] = {'A', 'B', 'D', 'F', 'H', 'K',
                                            'M', 'O', 'R', 'S', 'T', 'W'};
    /* А Б Г Д И К М О П С Т Х */
    static const uint16_t cyrillic[VOLUMES] = {0x410, 0x411, 0x413, 0x414, 0x418, 0x41a,
                                               0x41c, 0x41e, 0x41f, 0x421, 0x422, 0x425};
    return !strcmp(a->lang, "ru") || !strcmp(a->lang, "uk") ? cyrillic : latin;
}
/* The volume that has the word, -1 when it is in none. */
static int volume_of(const wiki_t *a, const char *word)
{
    uint32_t c = simple(gfx_utf8(&word, word + strlen(word)));
    /* Letters of Ukrainian that Unicode has behind the others: ґ, є, і, ї. */
    c = c == 0x491 ? 0x433 : c == 0x454 ? 0x435 : c == 0x456 || c == 0x457 ? 0x438 : c;
    const uint16_t *label = labels(a);
    uint32_t last = *label == 'A' ? 'z' : 0x44f;
    int i = -1;
    while (c <= last && i + 1 < VOLUMES && simple(label[i + 1]) <= c)
        i++;
    return i;
}
static uint32_t capital(uint32_t c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 0xe0 && c < 0xff && c != 0xf7) || (c >= 0x430 && c < 0x450))
        return c - 32;
    if (c >= 0x450 && c < 0x460)
        return c - 80;
    /* From here on a capital and its small letter are neighbours. */
    if ((c >= 0x139 && c < 0x149) || (c >= 0x179 && c < 0x17f))
        return c & 1 ? c : c - 1;
    return (c >= 0x100 && c < 0x178 && c != 0x131 && c != 0x138 && c != 0x149) || c == 0x491
               ? c & ~1u
               : c;
}
static void volume(gfx_surface_t *s, int i, int up, uint32_t letter, unsigned cloth, unsigned edge,
                   unsigned band)
{
    int x = i * 241 / VOLUMES, w = (i + 1) * 241 / VOLUMES - x - 1, y = SHELF - up;
    char text[4];
    size_t n = utf8(text, letter);
    box(s, x, y, w, BOTTOM - y + 6, 2.5, cloth);
    fill(s, x + 2, y, w - 4, 1, edge);
    /* The bands end before the edges, so that they belong to a spine and not to a table. */
    for (int k = 0; k < 2; k++)
        fill(s, x + 3, y + 9 + 20 * k, w - 6, 1, band);
    fill(s, x + 3, SHELF + 41, w - 6, 2, edge);
    gfx_style_t st = {os_font(CaptionB), GFX_CENTER, 0, ink(PAPER)};
    gfx_text(s, x + (w + 1) / 2, y + 24, text, n, &st);
}
static unsigned between(unsigned from, unsigned to, int part)
{
    unsigned c = 0;
    for (int i = 0; i < 24; i += 8) {
        int u = from >> i & 255, v = to >> i & 255;
        c |= (unsigned)(u + (v - u) * part / 256) << i;
    }
    return c;
}
/* `how` it went with the word, whose volume is out. */
static void shelf(const wiki_t *a, gfx_surface_t *s, int64_t now, outcome_t how, const char *word)
{
    int t = a->slid ? (int)((now - a->slid) * 256 / SLIDE) : 256;
    t = t < 0 ? 0 : t > 256 ? 256 : t;
    int out = 256 - (256 - t) * (256 - t) / 256;
    bool wrong = how == BUSY || how == FAILED;
    const uint16_t *label = labels(a);
    word += strspn(word, " ");
    uint32_t wanted = capital(gfx_utf8(&word, word + strlen(word)));
    for (int i = 0; i < VOLUMES; i++) {
        /* K has Ł in it. The volume that is out shows the letter that was typed. */
        uint32_t letter = i == a->volume && wanted ? wanted : label[i];
        int part = i == a->volume ? out : i == a->before ? 256 - out : 0;
        if (how == OFFLINE)
            volume(s, i, PULLED * part / 256, letter, LOST, 0xb9bfc6, SHADE);
        else if (how == NOTHING && i == a->volume) {
            int x = i * 241 / VOLUMES, w = (i + 1) * 241 / VOLUMES - x - 1;
            char text[4];
            size_t n = utf8(text, letter);
            fill(s, x, SHELF, w, BOTTOM - SHELF, SHADE);
            gfx_style_t st = {os_font(CaptionB), GFX_CENTER, 0, ink(GREY)};
            gfx_text(s, x + (w + 1) / 2, SHELF + 24, text, n, &st);
        } else
            volume(s, i, PULLED * part / 256, letter,
                   between(DEEP, wrong && i == a->volume ? RED : LINK, part),
                   between(0x5578b8, wrong && i == a->volume ? 0xd06a6a : 0x7ea0e6, part),
                   between(BAND, wrong && i == a->volume ? 0xf0b8b8 : PALE, part));
    }
}

/* ---- Searching ---- */

static bool long_wait(const wiki_t *a, int64_t now)
{
    return a->said && now >= a->said + UNSAID &&
           (a->reading ? a->turning || (a->request && a->state == WAITING)
                       : a->request != NO_REQUEST);
}

static void draw_field(const wiki_t *a, gfx_surface_t *s)
{
    char tab[8];
    snprintf(tab, sizeof tab, *a->query ? "%s" : "Tab %s", a->lang);
    for (char *p = tab + strlen(tab) - 2; *p; p++)
        *p = (char)(*p - 32);
    box(s, 8, 7, 224, 29, 4, LINK);
    box(s, 10, 9, 220, 25, 2.5, PAPER);
    ring(s, 21.5, 20, 5, 1.8, GREY);
    line(s, 25.3, 23.8, 28.5, 27, 2, GREY);
    R(224, 26, tab, CaptionB, GREY);
    int room = 224 - width(tab, CaptionB) - 8 - 36;
    if (!*a->query) {
        fill(s, 36, 13, 2, 18, LINK);
        fit(40, 27, T(SEARCH), Row, GREY, room);
        return;
    }
    const char *t = a->query;
    while (*t && width(t, Row) > room - 3)
        t = next_char(t);
    int w = fit(36, 27, t, Row, INK, room);
    fill(s, 36 + w + 1, 13, 2, 18, LINK);
}

static int list_count(const wiki_t *a)
{
    return *a->query ? a->rows : a->scan == SCANNED && a->recents ? a->recents + 1 : 0;
}
static void draw_results(wiki_t *a, gfx_surface_t *s)
{
    enum { VISIBLE = 3 };
    char query[QUERY], title[2 * TITLE_SIZE];
    trimmed(a, query);
    int first = first_row(a->row, a->rows, VISIBLE);
    for (int i = first; i < a->rows && i < first + VISIBLE; i++) {
        const row_t *r = row_at(a, i);
        int y = LIST + (i - first) * ROW, base = y + (r->about[0] ? 14 : 20);
        bool on = i == a->row;
        if (on)
            fill(s, 0, y, 240, ROW, LINK);
        unsigned c = on ? PAPER : INK;
        tidy(title, sizeof title, r->title);
        size_t n = same_start(title, query);
        int x = LEFT;
        if (n) {
            char typed_part[2 * TITLE_SIZE];
            memcpy(typed_part, title, n);
            typed_part[n] = 0;
            x += fit(x, base, typed_part, Row, c, COLUMN);
        }
        if (title[n] && x < LEFT + COLUMN - 12)
            fit(x, base, title + n, RowB, c, LEFT + COLUMN - x);
        style_text(s, LEFT, y + 27, r->about, Caption, on ? PALE : GREY, COLUMN);
    }
    scrollbar(s, LIST, VISIBLE * ROW, first, VISIBLE, a->rows);
}
static void draw_recent(const wiki_t *a, gfx_surface_t *s)
{
    enum { VISIBLE = 4 };
    int total = a->recents + 1, first = first_row(a->row, total, VISIBLE);
    for (int i = first; i < total && i < first + VISIBLE; i++) {
        int y = LIST + (i - first) * RECENT_ROW, room = COLUMN;
        bool on = i == a->row;
        if (on)
            fill(s, 0, y, 240, RECENT_ROW, LINK);
        if (i == 1) {
            R(228, y + 16, T(RECENT), Caption, on ? PALE : GREY);
            room -= width(T(RECENT), Caption) + 8;
        }
        style_text(s, LEFT, y + 17, i ? a->recent[i - 1].title : T(RANDOM), RowB,
                   on  ? PAPER
                   : i ? INK
                       : LINK,
                   room);
    }
    scrollbar(s, LIST, VISIBLE * RECENT_ROW, first, VISIBLE, total);
}
/* What is the case and what to do about it, above the shelf. */
static void say_above(gfx_surface_t *s, const char *what, const char *hint, bool pulled)
{
    int y = pulled ? 54 : 58; /* Higher when a volume is out below it. */
    L(LEFT, y, what, Medium, INK);
    L(LEFT, pulled ? y + 16 : y + 17, hint, Small, GREY);
}
static void draw_search(wiki_t *a, gfx_surface_t *s, int64_t now)
{
    int count = list_count(a);
    clear(s, PAPER);
    draw_field(a, s);
    if (!*a->query) {
        if (count * RECENT_ROW <= SHELF - LIST &&
            (a->scan == SCANNED || now >= a->scan_since + UNSAID))
            shelf(a, s, now, a->outcome, a->query);
        if (count)
            draw_recent(a, s);
        else if (a->scan == SCANNED)
            say_above(s, T(TOPIC), T(RANDOM_HINT), false);
        return;
    }
    if (count * ROW <= SHELF - PULLED - LIST)
        shelf(a, s, now, a->outcome, a->query);
    if (count)
        draw_results(a, s);
    else if (a->outcome == NOTHING)
        say_above(s, T(NOTHING), T(OTHER_WORDS), false);
    else if (a->outcome == OFFLINE)
        say_above(s, T(OFFLINE), T(CHECK_NETWORK), false);
    else if (a->outcome == BUSY)
        say_above(s, T(BUSY), T(AGAIN), a->volume >= 0);
    else if (a->outcome == FAILED)
        say_above(s, T(FAILED), T(AGAIN), a->volume >= 0);
}

/* ---- Reading ---- */

static bool listed(const head_t *h)
{
    return h->level < 4;
}
static int listed_count(const wiki_t *a)
{
    int n = 0;
    for (int i = 0; i < a->head_count; i++)
        n += listed(&a->heads[i]);
    return n;
}
/* The heading that row `i` of the contents stands for, NULL for the beginning. */
static const head_t *listed_at(const wiki_t *a, int i)
{
    for (int k = 0; k < a->head_count; k++)
        if (listed(&a->heads[k]) && !--i)
            return &a->heads[k];
    return NULL;
}
/* The row of the contents for the page that is shown. */
static int section_now(const wiki_t *a)
{
    int n = 0;
    for (int i = 0; i < a->head_count && a->heads[i].at <= a->page.from; i++)
        n += listed(&a->heads[i]);
    return a->page.from ? n : 0;
}

static void draw_footer(const wiki_t *a, gfx_surface_t *s)
{
    uint32_t end = a->page.next;
    int read = a->done && a->total ? (int)((uint64_t)end * COLUMN / a->total) : 0, room = COLUMN;
    fill(s, LEFT, FOOTER, COLUMN, 1, RULE);
    if (read)
        fill(s, LEFT, FOOTER - 1, read, 2, LINK);
    for (int i = 0; a->done && i < a->head_count; i++)
        if (a->heads[i].level == 2 && a->heads[i].at)
            fill(s, LEFT + (int)((uint64_t)a->heads[i].at * COLUMN / a->total) - 1, FOOTER - 1, 2,
                 2, PAPER);
    if (a->done) {
        char part[8];
        snprintf(part, sizeof part, "%d%%", (int)((uint64_t)end * 100 / a->total));
        R(228, 131, part, Caption, GREY);
        room -= width(part, Caption) + 10;
    }
    int listed_rows = listed_count(a), section = section_now(a);
    const head_t *h = section ? listed_at(a, section) : NULL;
    const char *name = a->stuck        ? T(NEEDS_CARD)
                       : h             ? h->name
                       : !a->page.from ? (listed_rows ? T(ENTER_CONTENTS) : "")
                       : listed_rows   ? T(INTRODUCTION)
                                       : a->article.title;
    style_text(s, LEFT, 131, name, Caption, GREY, room);
}
/* Also while the text is on its way, so that nothing moves when it comes. */
static int draw_title(const wiki_t *a, gfx_surface_t *s, bool nameless)
{
    char title[2 * TITLE_SIZE];
    int rule = title_rule(&a->article);
    tidy(title, sizeof title, nameless ? T(RANDOM) : a->article.title);
    wrapped(s, LEFT, 24, title, Title, INK, COLUMN, 2, 22);
    if (a->article.about[0])
        style_text(s, LEFT, rule - 7, a->article.about, Caption, GREY, COLUMN);
    fill(s, LEFT, rule, COLUMN, 1, RULE);
    return rule;
}
/* No text: the title, what is the case, and the shelf that the volume comes from. */
static void draw_absent(const wiki_t *a, gfx_surface_t *s, int64_t now)
{
    bool nameless = !a->article.title[0], late = long_wait(a, now);
    if (a->state == WAITING) {
        if (nameless && !late)
            return;
        int rule = draw_title(a, s, nameless);
        if (!late)
            return;
        shelf(a, s, now, WAITING, a->article.title);
        if (rule <= 47)
            L(LEFT, rule + 18, T(LOADING), Small, GREY);
        return;
    }
    style_text(s, LEFT, 24, nameless ? T(RANDOM) : a->article.title, Title, INK, COLUMN);
    fill(s, LEFT, 33, COLUMN, 1, RULE);
    shelf(a, s, now, a->state, a->article.title);
    say_above(s,
              a->state == NOTHING   ? T(NO_TEXT)
              : a->state == OFFLINE ? T(OFFLINE)
              : a->state == BUSY    ? T(BUSY)
                                    : T(FAILED),
              a->state != NOTHING ? T(AGAIN)
              : a->random         ? T(ANOTHER)
                                  : T(GO_BACK),
              true);
}
/* The page is torn off at `y`. Under it is the cloth of the cover, with what is missing. */
static void draw_tear(const wiki_t *a, gfx_surface_t *s, int y)
{
    static const uint8_t edge[] = {4,  7, 5, 10, 8, 12, 7, 9, 3, 6,  2,  7, 10, 8, 13, 9,
                                   12, 6, 4, 6,  1, 4,  8, 5, 9, 12, 10, 6, 9,  5, 7};
    for (int x = 0; x < 240; x++) {
        int i = x / 8, at = y + (edge[i] * (8 - x % 8) + edge[i + 1] * (x % 8)) / 8;
        fill(s, x, at, 1, 2, i % 3 ? SHADE : PALE); /* The fibres of the paper. */
        fill(s, x, at + 2, 1, BOTTOM - at - 2, DEEP);
    }
    uint32_t free_kb, total_kb;
    int middle = (y + 8 + BOTTOM) / 2;
    L(LEFT, middle - 1, a->cut == NO_ROOM ? T(NO_ROOM) : T(BROKEN_OFF), Medium, PAPER);
    L(LEFT, middle + 17,
      a->cut != NO_ROOM               ? T(AGAIN)
      : os_space(&free_kb, &total_kb) ? T(FREE_CARD)
                                      : T(INSERT_CARD),
      Small, PALE);
}
static void draw_article(wiki_t *a, gfx_surface_t *s, int64_t now)
{
    const page_t *p = &a->page;
    clear(s, PAPER);
    if (a->state != FOUND) {
        draw_absent(a, s, now);
        return;
    }
    if (!p->from)
        draw_title(a, s, false);
    static const os_font_t fonts[] = {Small, Medium, SmallB};
    for (int i = 0; i < p->count; i++) {
        const line_t *l = &p->line[i];
        if (l->kind == TEAR) {
            draw_tear(a, s, l->y);
            return;
        }
        if (l->at < a->start || l->at + l->size > a->start + a->size)
            continue;
        gfx_style_t st = {os_font(fonts[l->kind]), GFX_LEFT, 0, ink(INK)};
        gfx_text(s, LEFT, l->y, a->text + (l->at - a->start), l->size, &st);
        if (l->rule)
            fill(s, LEFT, l->y + 6, COLUMN, 1, RULE);
    }
    draw_footer(a, s);
}
static void draw_contents(const wiki_t *a, gfx_surface_t *s)
{
    enum { VISIBLE = 4, HEIGHT = 25, TOP = 33 };
    int total = listed_count(a) + 1, first = first_row(a->pick, total, VISIBLE);
    clear(s, PAPER);
    L(LEFT, 21, T(CONTENTS), Medium, INK);
    fill(s, LEFT, 29, COLUMN, 1, RULE);
    for (int i = first; i < total && i < first + VISIBLE; i++) {
        const head_t *h = listed_at(a, i);
        int y = TOP + (i - first) * HEIGHT, x = LEFT + (h && h->level > 2 ? 14 : 0);
        bool on = i == a->pick;
        if (on)
            fill(s, 0, y, 240, HEIGHT, LINK);
        style_text(s, x, y + 17, h ? h->name : T(INTRODUCTION), h && h->level > 2 ? Small : SmallB,
                   on ? PAPER : INK, 228 - x);
    }
    scrollbar(s, TOP, VISIBLE * HEIGHT, first, VISIBLE, total);
}
