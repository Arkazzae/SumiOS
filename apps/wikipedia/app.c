#include "../common/picker.h"

enum { ACCENT = 0x9ac4ff, ARTICLE = 24576, ROWS = 3, LINES = 5 };
typedef struct {
    char title[96];
    uint32_t offset, size;
} entry_t;
_Static_assert(sizeof(entry_t) == 104, "SWK index");
typedef struct {
    picker_t list;
    os_file_t *file;
    uint32_t bytes, count, selected;
    entry_t results[ROWS];
    char query[96], body[ARTICLE + 1];
    uint16_t pages[ARTICLE / LINES + 2];
    int row, page, matches;
    bool reading, more;
} wiki_t;

static void start(void *app, int64_t now)
{
    (void)now;
    wiki_t *a = app;
    browse(&a->list, "/wiki", ".swk", NULL);
}
static void finish(void *app)
{
    wiki_t *a = app;
    stop_scan(&a->list);
    if (a->file)
        os_close(a->file);
    a->file = NULL;
    os_typing(false);
}

static uint32_t letter(const char **p, const char *end)
{
    uint32_t c = folded(gfx_utf8(p, end));
    switch (c) {
    case 0x104:
    case 0x106:
    case 0x118:
    case 0x141:
    case 0x143:
    case 0x15a:
    case 0x179:
    case 0x17b:
        return c + 1;
    case 0xd3:
        return 0xf3;
    default:
        return c;
    }
}
/* Zero also includes longer titles with the requested prefix. */
static int compare(const char *title, const char *query)
{
    const char *x = title + strlen(title), *y = query + strlen(query);
    while (query < y) {
        if (title == x)
            return -1;
        int diff = (int)letter(&title, x) - (int)letter(&query, y);
        if (diff)
            return diff;
    }
    return 0;
}
static bool entry(wiki_t *a, uint32_t i, entry_t *e)
{
    return i < a->count && os_seek(a->file, 8 + i * sizeof *e) &&
           os_read(a->file, e, sizeof *e) == sizeof *e && e->title[0] && !e->title[95] &&
           valid_utf8(e->title, strlen(e->title)) && e->size && e->size <= ARTICLE &&
           e->offset >= 8 + a->count * sizeof *e && e->offset <= a->bytes &&
           e->size <= a->bytes - e->offset;
}
static bool search(wiki_t *a)
{
    uint32_t lo = 0, hi = a->count;
    while (lo < hi && *a->query) {
        uint32_t mid = lo + (hi - lo) / 2;
        entry_t e;
        if (!entry(a, mid, &e))
            return false;
        if (compare(e.title, a->query) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    a->selected = lo;
    a->row = a->matches = 0;
    for (int i = 0; i < ROWS && lo + i < a->count; i++) {
        if (!entry(a, lo + i, &a->results[i]))
            return false;
        if (compare(a->results[i].title, a->query))
            break;
        a->matches++;
    }
    return true;
}
static bool move(wiki_t *a, int dir)
{
    if (!a->matches)
        return true;
    if (a->row + dir >= 0 && a->row + dir < a->matches) {
        a->row += dir;
        a->selected += dir;
        return true;
    }
    if (dir < 0) {
        if (!a->selected)
            return true;
        entry_t prev;
        if (!entry(a, a->selected - 1, &prev))
            return false;
        if (!compare(prev.title, a->query)) {
            memmove(a->results + 1, a->results, (ROWS - 1) * sizeof prev);
            a->results[0] = prev;
            a->selected--;
        }
        return true;
    }
    if (a->matches < ROWS || a->selected + 1 >= a->count)
        return true;
    entry_t e;
    if (!entry(a, a->selected + 1, &e))
        return false;
    if (!compare(e.title, a->query)) {
        memmove(a->results, a->results + 1, (ROWS - 1) * sizeof e);
        a->results[ROWS - 1] = e;
        a->selected++;
    }
    return true;
}
static bool open_index(wiki_t *a)
{
    char magic[4];
    a->file = pick_file(&a->list, &a->bytes);
    if (!a->file || os_read(a->file, magic, 4) != 4 || memcmp(magic, "SWK1", 4) ||
        os_read(a->file, &a->count, 4) != 4 || !a->count ||
        a->count > (a->bytes - 8) / sizeof(entry_t))
        return false;
    a->query[0] = 0;
    a->reading = false;
    os_typing(true);
    return search(a);
}
static bool read_page(wiki_t *a)
{
    entry_t *e = &a->results[a->row];
    if (!os_seek(a->file, e->offset) || os_read(a->file, a->body, e->size) != e->size ||
        !valid_utf8(a->body, e->size))
        return false;
    a->body[e->size] = 0;
    a->reading = true;
    a->page = 0;
    os_typing(false);
    return true;
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    wiki_t *a = app;
    bool ok = true;
    if (!a->file) {
        if (pick_key(&a->list, k))
            return true;
        if (k->code != OS_KEY_ENTER)
            return false;
        if (a->list.count)
            ok = open_index(a);
    } else if (k->kind == OS_RELEASE)
        return true;
    else if (a->reading) {
        if (k->code == OS_KEY_ESC) {
            a->reading = false;
            os_typing(true);
        } else if (arrow(k->code) < 0 && a->page)
            a->page--;
        else if ((arrow(k->code) > 0 || k->code == ' ') && a->more)
            a->page++;
    } else if (k->code == OS_KEY_ESC)
        finish(a);
    else if (k->code == OS_KEY_ENTER && a->matches)
        ok = read_page(a);
    else if (arrow(k->code))
        ok = move(a, arrow(k->code));
    else if (edit(a->query, sizeof a->query, k, false))
        ok = search(a);
    if (!ok) {
        finish(a);
        a->list.failed = true;
    }
    return true;
}

/* A page as the reader draws it, `y` its top. The colours differ on a page that is not there. */
static void sheet(gfx_surface_t *s, int y, bool there)
{
    enum { X = 152 };
    faint(s, X, y, 100, there ? 80 : 100, 6, there ? 0xf5f2eb : WHITE, there ? 255 : 24);
    faint(s, X + 10, y + 10, 44, 7, 2, there ? 0x195395 : ACCENT, there ? 255 : 110);
    faint(s, X + 10, y + 22, 90, 1, 0, there ? 0xbed0dd : WHITE, there ? 255 : 40);
    static const uint8_t longest[] = {36, 33, 37, 28, 78, 78, 78};
    for (int i = 0; i < 7; i++)
        faint(s, X + 10, y + 28 + i * 7, longest[i], 3, 1.5, there ? 0x8a94a3 : WHITE,
              there ? 255 : 40);
    if (!there)
        return;
    /* The picture beside the text. */
    fill(s, X + 54, y + 28, 40, 25, 0x9ac4ff);
    circle(s, X + 65, y + 35, 3.5, 0xffe08a);
    tri(s, X + 54, y + 53, X + 70, y + 38, X + 85, y + 53, 0x3d7a5c);
    tri(s, X + 69, y + 53, X + 84, y + 34, X + 103, y + 53, 0x195395);
}
static void open_article(gfx_surface_t *s, bool broken)
{
    sheet(s, 32, true);
    if (!broken)
        return;
    /* Torn off below the first lines. */
    static const uint8_t edge[][2] = {{150, 113}, {150, 99}, {160, 90}, {169, 98},
                                      {181, 87},  {191, 95}, {204, 82}, {214, 91},
                                      {227, 80},  {240, 87}, {240, 113}};
    enum { POINTS = sizeof edge / sizeof *edge };
    gfx_point_t p[POINTS];
    for (int i = 0; i < POINTS; i++)
        p[i] = (gfx_point_t){FX(edge[i][0]), FX(edge[i][1])};
    gfx_polygon(s, p, POINTS, ink(NIGHT));
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    wiki_t *a = app;
    if (!a->file)
        return pick_draw(&a->list, s, now, T(TITLE), ACCENT, open_article);
    if (a->reading) {
        clear(s, 0xf5f2eb);
        fit(12, 21, a->results[a->row].title, Medium, 0x195395, 176);
        char number[16];
        snprintf(number, sizeof number, "%d", a->page + 1);
        R(228, 20, number, CaptionB, 0x47617e);
        const char *p = a->body + a->pages[a->page];
        gfx_style_t st = {os_font(Small), GFX_LEFT, 0, ink(NIGHT)};
        for (int i = 0; i < LINES && *p; i++) {
            size_t n = line_bytes(p, Small, 216);
            gfx_text(s, 12, 42 + 17 * i, p, n, &st);
            p = line_next(p, n);
        }
        a->pages[a->page + 1] = (uint16_t)(p - a->body);
        a->more = *p != 0;
        fill(s, 12, 117, 216, 1, 0xbed0dd);
        L(12, 131, T(TITLE), CaptionB, 0x47617e);
        if (a->page || a->more)
            R(228, 131, T(NEXT), Caption, 0x47617e);
    } else {
        clear(s, NIGHT);
        box(s, 8, 7, 224, 29, 7, 0x263552);
        if (*a->query)
            field(s, 15, 27, a->query, 209, WHITE, true);
        else
            L(15, 27, T(SEARCH), Row, SOFT);
        if (!a->matches) {
            sheet(s, 46, false);
            beside(s, 88, BESIDE, T(NONE), T(SHORTER), WHITE, SOFT);
        }
        for (int i = 0; i < a->matches; i++) {
            int y = 43 + i * 29;
            if (i == a->row)
                box(s, 8, y, 224, 28, 6, ACCENT);
            fit(15, y + 19, a->results[i].title, RowB, i == a->row ? NIGHT : WHITE, 209);
        }
    }
    return OS_NEVER;
}
const os_app_t app_wikipedia = {SUMIOS_API, sizeof(wiki_t), start, finish, key, draw};
