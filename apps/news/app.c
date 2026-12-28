/* Cache complete editions so a failed refresh never drops today's articles. */
#include "../common/list.h"
#include "../common/vacant.h"

enum { SOURCES, LIST, ARTICLE };
enum { FEED, TITLE, TIME, CONTENT, COLS };
enum { Accent = 0xffab6b, AccentOnWhite = 0x9c3900 };
typedef struct {
    int screen, total, count, source, selected, scroll, feeds, status;
    bool more, save_failed;
    int64_t refreshed;
    vacancy_t vacancy;
    char data[18000], *rows[32 * COLS], *names[33];
    int tally[33], items[32];
    uint32_t generation;
} news_t;

typedef struct {
    uint32_t magic, generation, bytes, hash;
} header_t;
static const char *path(unsigned slot)
{
    return slot & 1 ? "/news/b.dat" : "/news/a.dat";
}
static uint32_t hash(const char *p, size_t n)
{
    uint32_t h = 2166136261u;
    while (n--)
        h = (h ^ (unsigned char)*p++) * 16777619u;
    return h;
}
static void filter(news_t *a)
{
    a->count = a->selected = 0;
    for (int i = 0; i < a->total; i++)
        if (!a->source || !strcmp(a->rows[i * COLS + FEED], a->names[a->source]))
            a->items[a->count++] = i;
}
static void index_list(news_t *a, int total)
{
    a->total = total;
    split(a->data, a->rows, total, COLS);
    a->source = a->feeds = 0;
    a->names[0] = (char *)T(ALL);
    a->tally[0] = total;
    for (int i = 0; i < total; i++) {
        char *name = a->rows[i * COLS + FEED];
        int j = 1;
        while (j <= a->feeds && strcmp(a->names[j], name))
            j++;
        if (j > a->feeds) {
            a->feeds = j;
            a->names[j] = name;
            a->tally[j] = 0;
        }
        a->tally[j]++;
    }
    filter(a);
}
static header_t inspect(int slot)
{
    os_file_t *f = os_open(path(slot), OS_READ);
    header_t h = {0};
    if (!f)
        return h;
    if (os_read(f, &h, sizeof h) != sizeof h || h.magic != 0x33535352 || !h.bytes ||
        h.bytes >= 18000 || (int)(h.generation & 1) != slot)
        h.generation = 0;
    os_close(f);
    return h;
}
static bool load(news_t *a)
{
    header_t headers[] = {inspect(0), inspect(1)};
    int slot = headers[1].generation > headers[0].generation;
    for (int i = 0; i < 2; i++, slot ^= 1) {
        header_t h = headers[slot];
        if (!h.generation)
            continue;
        os_file_t *f = os_open(path(slot), OS_READ);
        if (!f)
            continue;
        bool ok = os_seek(f, sizeof h) && os_read(f, a->data, h.bytes) == h.bytes;
        os_close(f);
        if (!ok || hash(a->data, h.bytes) != h.hash || !valid_utf8(a->data, h.bytes))
            continue;
        a->data[h.bytes] = 0;
        int n = records(a->data, COLS, 32);
        if (n <= 0)
            continue;
        a->generation = h.generation;
        index_list(a, n);
        return true;
    }
    a->total = a->feeds = a->count = a->source = 0;
    return false;
}
static bool save(news_t *a, unsigned n)
{
    os_make_folder("/news");
    header_t h = {0x33535352, a->generation + 1, n, hash(a->data, n)};
    os_file_t *f = os_open(path(h.generation), OS_WRITE);
    if (!f)
        return false;
    bool ok = os_write(f, &h, sizeof h) && os_write(f, a->data, n);
    if (!os_close(f) || !ok)
        return false;
    a->generation = h.generation;
    return true;
}
static void refresh(news_t *a)
{
    a->save_failed = false;
    a->status = ask("list", "", sizeof a->data);
}
static void open_app(void *app, int64_t now)
{
    (void)now;
    news_t *a = app;
    if (!load(a))
        refresh(a);
}
static void close_app(void *app)
{
    (void)app;
    os_cancel();
}
static void finish(news_t *a, int64_t now)
{
    int n = os_response(a->data, sizeof a->data - 1);
    if (n < 0) {
        a->status = n;
        return;
    }
    a->data[n] = 0;
    int count = valid_utf8(a->data, n) ? records(a->data, COLS, 32) : -1;
    a->screen = SOURCES;
    a->status = 0;
    a->vacancy.known = count >= 0;
    if (count <= 0) {
        load(a);
        if (count < 0)
            a->status = OS_FAILED_REQUEST;
        return;
    }
    a->save_failed = !save(a, n);
    index_list(a, count);
    a->refreshed = now;
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    news_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    int c = lower(k->code), d = arrow(c);
    if (a->status == OS_PENDING) {
        if (c == OS_KEY_ESC) {
            os_cancel();
            a->status = 0;
        }
        return true;
    }
    a->status = 0;
    a->save_failed = false;
    if (c == OS_KEY_ESC) {
        if (a->screen == SOURCES)
            return false;
        a->screen--;
    } else if (c == 'r' || (c == OS_KEY_ENTER && !a->total))
        refresh(a);
    else if (a->screen == SOURCES && a->total) {
        if (d)
            a->source = step(a->source, d, a->feeds + 1);
        else if (c == OS_KEY_ENTER) {
            filter(a);
            a->screen = LIST;
        }
    } else if (a->screen == LIST) {
        if (d)
            a->selected = step(a->selected, d, a->count);
        else if (c == OS_KEY_ENTER && a->count) {
            a->scroll = 0;
            a->screen = ARTICLE;
        }
    } else if (a->screen == ARTICLE) {
        if (d > 0 && a->more)
            a->scroll++;
        if (d < 0 && a->scroll)
            a->scroll--;
    }
    return true;
}
static void sources(news_t *a, gfx_surface_t *s)
{
    os_time_t t;
    char time[12];
    const char *hint = T(AGAIN);
    if (a->refreshed && os_time(&t)) {
        snprintf(time, sizeof time, "%d:%02d", t.hour, t.minute);
        hint = time;
    }
    int right = 220 - R(228, 22, hint, Caption, Dim);
    fit(12, 23, T(NEWS), Title, WHITE, right - 12);
    int start = first_row(a->source, a->feeds + 1, 4);
    for (int i = 0; i < 4 && i + start <= a->feeds; i++) {
        int n = start + i, y = 31 + 26 * i;
        bool on = n == a->source;
        list_card(s, y, 24, on);
        fit(16, y + 17, a->names[n], on ? RowB : Row, on ? Paper : WHITE, 181);
        char b[16];
        snprintf(b, sizeof b, "%d", a->tally[n]);
        R(224, y + 17, b, SmallB, on ? AccentOnWhite : Accent);
    }
}
static int headline(gfx_surface_t *s, const char *t, int y, os_font_t font, unsigned col)
{
    int lines = font == Title ? 3 : 2;
    for (int i = 1; i < lines; i++) {
        size_t n = line_bytes(t, font, 216);
        gfx_text(s, 12, y, t, n, &(gfx_style_t){os_font(font), GFX_LEFT, 0, ink(col)});
        if (!t[n])
            return y;
        t = line_next(t, n);
        y += font == Title ? 21 : 18;
    }
    L(12, y, t, font, col);
    return y;
}
static void stories(news_t *a, gfx_surface_t *s)
{
    int start = first_row(a->selected, a->count, 3), y = 3;
    const char *selected = a->rows[COLS * a->items[a->selected] + TITLE];
    bool expand = width(selected, RowB) > 216;
    for (int i = start; i < a->count && i < start + 3; i++) {
        char **row = a->rows + COLS * a->items[i];
        bool on = i == a->selected;
        /* Only the current headline wraps. Its neighbours stay in view. */
        bool wrap = on && expand;
        int height = !expand ? 42 : wrap ? 54 : 36;
        list_card(s, y, height, on);
        if (wrap)
            headline(s, row[TITLE], y + 16, RowB, Paper);
        else
            L(12, y + (expand ? 16 : 19), row[TITLE], on ? RowB : Row, on ? Paper : WHITE);
        int bottom = y + height - 5;
        int time = label(s, 226, bottom, row[TIME], Caption, on ? OnWhite : Dim, GFX_RIGHT, 68);
        fit(14, bottom, row[FEED], CaptionB, on ? AccentOnWhite : Accent, 206 - time);
        y += height + 2;
    }
}
/* The front page. When there is no news, its picture and its text are missing. */
static void newspaper(gfx_surface_t *s, mood_t mood)
{
    enum {
        Sheet = 0xf1ebe4,
        Under = 0xb9aea3,
        Print = 0x3a3029,
        Text = 0xb5aaa0,
        Hills = 0xc4622a
    };
    unsigned print = lit(Print, mood), text = lit(Text, mood);
    box(s, 168, 66, 66, 90, 4, lit(Under, mood));
    box(s, 154, 59, 72, 96, 4, lit(Sheet, mood));
    if (mood == DARK)
        print = text = 0x4a4a4a;
    box(s, 161, 65, 58, 8, 1.5, print);
    fill(s, 161, 77, 58, 1, text);
    box(s, 161, 82, 58, 5, 1.5, print);
    box(s, 161, 90, 39, 5, 1.5, print);
    if (mood != WHOLE) {
        box(s, 161, 101, 58, 40, 2, text);
        box(s, 163, 103, 54, 40, 1, lit(Sheet, mood));
        return;
    }
    box(s, 161, 101, 31, 25, 2, Accent);
    circle(s, 184, 108, 3.5, Sheet);
    tri(s, 161, 126, 170, 110, 180, 126, Hills);
    tri(s, 173, 126, 182, 116, 191, 126, Hills);
    for (int y = 102; y < 127; y += 6)
        box(s, 197, y, y == 120 ? 14 : 22, 2.5, 1, text);
    box(s, 161, 131, 58, 2.5, 1, text);
}
static void no_news(news_t *a, gfx_surface_t *s, int64_t now)
{
    L(12, 23, T(NEWS), Title, WHITE);
    if (!vacant(s, &a->vacancy, a->status, now, (words_t){T(EMPTY), T(EMPTY_HINT), T(AGAIN)},
                (words_t){T(NEEDS_SETUP), T(SETUP_HINT), T(AGAIN)}, newspaper))
        list_places(s, 31, 24, 26, 4);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    news_t *a = app;
    if (a->status == OS_PENDING)
        finish(a, now);
    clear(s, Paper);
    if (!a->total)
        no_news(a, s, now);
    else if (a->screen == SOURCES)
        sources(a, s);
    else if (a->screen == LIST)
        stories(a, s);
    else {
        char **row = a->rows + COLS * a->items[a->selected];
        fit(12, 17, row[FEED], Caption, Accent, 150);
        label(s, 228, 17, row[TIME], Caption, Dim, GFX_RIGHT, 62);
        int y = headline(s, row[TITLE], 38, Title, WHITE) + 24;
        a->more = paragraph(s, row[CONTENT], y, (130 - y) / 19 + 1, a->scroll, Row, WHITE, false);
    }
    bool quiet = unsaid(&a->vacancy.wait, a->status, now);
    if (a->total && a->status && !quiet)
        toast(s, reason(a->status));
    if (a->save_failed)
        toast(s, T(STORAGE));
    return a->status == OS_PENDING ? look_again(&a->vacancy.wait, now, 120000) : OS_NEVER;
}
const os_app_t app_news = {SUMIOS_API, sizeof(news_t), open_app, close_app, key, draw};
