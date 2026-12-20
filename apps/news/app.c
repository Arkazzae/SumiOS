/* Cache complete editions so a failed refresh never drops today's articles. */
#include "../common/service.h"

enum { SOURCES, LIST, ARTICLE };
enum { FEED, TITLE, TIME, CONTENT, COLS };
enum { Text = 0x191919, Faint = 0x545454, Accent = 0xa43800 };
typedef struct {
    int screen, total, count, source, selected, scroll, feeds, status;
    bool more, save_failed;
    int64_t refreshed;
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
    L(12, 24, T(NEWS), Title, Text);
    os_time_t t;
    if (a->refreshed && os_time(&t)) {
        char b[12];
        snprintf(b, sizeof b, "%d:%02d", t.hour, t.minute);
        R(228, 24, b, Caption, Faint);
    } else
        R(228, 24, T(AGAIN), Caption, Faint);
    int start = first_row(a->source, a->feeds + 1, 4);
    for (int i = 0; i < 4 && i + start <= a->feeds; i++) {
        int n = start + i, y = 34 + 25 * i;
        bool on = n == a->source;
        if (on)
            box(s, 4, y, 232, 24, 9, Text);
        else if (i && n - 1 != a->source)
            fill(s, 12, y - 1, 216, 1, 0xdddddd);
        fit(12, y + 17, a->names[n], on ? RowB : Row, on ? WHITE : Text, 181);
        char b[16];
        snprintf(b, sizeof b, "%d", a->tally[n]);
        R(228, y + 17, b, SmallB, on ? WHITE : Faint);
    }
}
static int headline(gfx_surface_t *s, const char *t, int y, os_font_t font, unsigned col)
{
    size_t n = line_bytes(t, font, 216);
    gfx_text(s, 12, y, t, n, &(gfx_style_t){os_font(font), GFX_LEFT, 0, ink(col)});
    if (t[n]) {
        y += font == Title ? 21 : 18;
        L(12, y, line_next(t, n), font, col);
    }
    return y;
}
static void stories(news_t *a, gfx_surface_t *s)
{
    int y = 0;
    for (int i = a->selected; i < a->count && y < 135; i++) {
        char **row = a->rows + COLS * a->items[i];
        int bottom = headline(s, row[TITLE], y + 16, RowB, Text) + 15;
        if (i == a->selected) {
            fill(s, 0, y, 240, bottom - y + 9, 0xeeeeee);
            headline(s, row[TITLE], y + 16, RowB, Text);
        }
        fit(12, bottom, row[FEED], Caption, Accent, 150);
        label(s, 228, bottom, row[TIME], Caption, Faint, GFX_RIGHT, 60);
        y = bottom + 9;
        fill(s, 12, y - 1, 216, 1, 0xdddddd);
    }
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    news_t *a = app;
    if (a->status == OS_PENDING)
        finish(a, now);
    clear(s, WHITE);
    if (!a->total)
        message(s, WHITE, Text, a->status ? reason(a->status) : T(EMPTY),
                a->status == OS_PENDING ? "" : T(AGAIN));
    else if (a->screen == SOURCES)
        sources(a, s);
    else if (a->screen == LIST)
        stories(a, s);
    else {
        char **row = a->rows + COLS * a->items[a->selected];
        fit(12, 17, row[FEED], Caption, Accent, 150);
        label(s, 228, 17, row[TIME], Caption, Faint, GFX_RIGHT, 62);
        int y = headline(s, row[TITLE], 38, Title, Text) + 24;
        a->more = paragraph(s, row[CONTENT], y, (130 - y) / 19 + 1, a->scroll, Row, Text, false);
    }
    if (a->total && a->status)
        toast(s, reason(a->status));
    if (a->save_failed)
        toast(s, T(STORAGE));
    return a->status == OS_PENDING ? now + 120000 : OS_NEVER;
}
const os_app_t app_news = {SUMIOS_API, sizeof(news_t), open_app, close_app, key, draw};
