/* Sumi Browser. A navigation fetches just the selected resource. The three
 * most recent pages live on the SD card only while the app stays open. */
#include "../common/ui.h"
#include "picture_size.h"

#include "../reader/reader.h"
#include "html.h"

enum { HISTORY = 3, STARS = 6, PIECE_SIZE = 2048, PAGE_LIMIT = 2 << 20 };
enum { HOME_VIEW, REQUEST_VIEW, READ_VIEW, NOTICE_VIEW, MEASURE_VIEW, IMAGE_VIEW };
enum { UNKNOWN_DATA, HTML_DATA, PLAIN_DATA, SEARCH_DATA, PNG_DATA, JPEG_DATA };
/* The frame is black like the system and a page is white paper. Blue means one thing, a link. */
enum {
    BLACK = 0x000000,
    CARD = 0x222222,
    MUTED = 0x999999,
    PAPER = 0xf7f7f8,
    INK = 0x17191c,
    QUIET = 0x62676e,
    LINK = 0x0b57d0,
};
enum { BAR = 20, ROW_H = 17, LEFT = 10, TILE_W = 92, TILE_H = 50, TILES = 2 };

typedef struct {
    uint8_t item;
    uint16_t colour;
    char name[32];
} site_t;

typedef struct {
    web_page_t trail[HISTORY], loading;
    int depth, mode, choice, kind, hops, status;
    uint32_t received, packed;
    char field[ADDRESS], target[ADDRESS], piece[PIECE_SIZE + 1];
    const char *notice, *about; /* What went wrong, and the address it went wrong with. */
    site_t site[STARS + 2];
    int sites;
    os_file_t *converted;
    bool select_all, reload, was_home;
    union {
        html_t html;
        jpeg_t jpg;
        uint16_t pixels[COVER_W * COVER_H];
        struct {
            png_t png;
            inflate_t z;
        } image;
        struct {
            web_row_t row[VISIBLE];
            int visible;
        } view;
    } work;
} browser_t;
_Static_assert(sizeof(browser_t) <= OS_MEMORY_MAX, "browser state");

static web_page_t *current(browser_t *b)
{
    return b->depth ? &b->trail[b->depth - 1] : NULL;
}

static void release(os_file_t **f)
{
    if (*f)
        os_close(*f);
    *f = NULL;
}

static void drop_oldest(browser_t *b)
{
    release(&b->trail[0].file);
    --b->depth;
    memmove(b->trail, b->trail + 1, b->depth * sizeof *b->trail);
}

static bool bookmark(int slot, char *out)
{
    char name[] = "site0";
    name[4] += (char)slot;
    size_t n = os_load(name, out, ADDRESS);
    return n >= 9 && n <= ADDRESS && !out[n - 1] && starts(out, "https://");
}

static int saved_slot(const char *url)
{
    char buf[ADDRESS];
    for (int i = 0; i < STARS; i++)
        if (bookmark(i, buf) && !strcmp(buf, url))
            return i;
    return -1;
}

static bool choice_url(int i, char *out)
{
    if (i < STARS)
        return bookmark(i, out);
    if (i == STARS || i == STARS + 1) {
        strcpy(out, i == STARS ? "https://news.ycombinator.com/" : "https://example.org/");
        return saved_slot(out) < 0; /* A saved one has its own tile. */
    }
    return false;
}

/* A colour of its own for each site, the same every time. */
static uint16_t site_colour(const char *host)
{
    static const unsigned colours[] = {0x3b5b92, 0x8a3f6b, 0x4a6b2f, 0x1f6b52,
                                       0x6a4a9c, 0x8c3b3b, 0x0f6a7d, 0xb4500f};
    uint32_t h = 2166136261u;
    for (; *host && *host != '/' && *host != '?'; host++)
        h = (h ^ (unsigned char)*host) * 16777619u;
    return rgb(colours[(h >> 16) % 8]);
}

static void load_sites(browser_t *b)
{
    char url[ADDRESS];
    b->sites = 0;
    for (int i = 0; i < STARS + 2; i++) {
        if (!choice_url(i, url))
            continue;
        site_t *t = &b->site[b->sites++];
        *t = (site_t){.item = (uint8_t)i, .colour = site_colour(site(url))};
        if (i >= STARS)
            strcpy(t->name, i == STARS ? "Hacker News" : "Example");
        else {
            char name[] = "name0";
            name[4] += (char)i;
            size_t n = os_load(name, t->name, sizeof t->name);
            if (!n || n > sizeof t->name || t->name[n - 1]) {
                url[8 + strcspn(url + 8, "/?")] = 0;
                copy_text(t->name, sizeof t->name, site(url));
            }
        }
    }
}

static void home(browser_t *b, bool edit_address)
{
    b->mode = HOME_VIEW;
    b->choice = -1;
    b->select_all = edit_address;
    b->field[0] = 0;
    if (edit_address && current(b)->search)
        asked(b->field, sizeof b->field, current(b)->url);
    else if (edit_address)
        strcpy(b->field, current(b)->url);
    load_sites(b);
    os_typing(true);
}

static void open_app(void *app, int64_t now)
{
    (void)now;
    home(app, false);
}

static void cancel_request(browser_t *b)
{
    if (b->mode == REQUEST_VIEW)
        os_cancel();
    release(&b->loading.file);
    release(&b->converted);
}

static void close_app(void *app)
{
    browser_t *b = app;
    cancel_request(b);
    while (b->depth)
        drop_oldest(b);
    os_typing(false);
}

static void alert(browser_t *b, const char *text)
{
    cancel_request(b);
    b->about = b->mode == HOME_VIEW   ? b->field
               : b->mode == READ_VIEW ? current(b)->url
                                      : b->loading.url;
    b->mode = NOTICE_VIEW;
    b->notice = text;
    os_typing(false);
}

static void failure(browser_t *b, int error)
{
    alert(b, error == OS_OFFLINE     ? T(OFFLINE)
             : error == OS_DENIED    ? T(DENIED)
             : error == OS_TOO_LARGE ? T(LARGE)
                                     : T(FAILED));
}

static void toggle_bookmark(browser_t *b)
{
    const web_page_t *page = current(b);
    int slot = saved_slot(page->url);
    char place[] = "site0", name[] = "name0", buf[ADDRESS];
    if (slot >= 0) {
        place[4] += (char)slot;
        name[4] += (char)slot;
        os_forget(place);
        os_forget(name);
        return;
    }
    for (int i = 0; i < STARS; i++)
        if (!bookmark(i, buf)) {
            place[4] += (char)i;
            name[4] += (char)i;
            if (!os_save(place, page->url, strlen(page->url) + 1)) {
                alert(b, T(SAVE_FAIL));
                return;
            }
            char title[sizeof b->site->name];
            copy_text(title, sizeof title, page->title);
            /* Without a title the tile shows the site. */
            os_save(name, title, *title ? strlen(title) + 1 : 0);
            return;
        }
    alert(b, T(FULL));
}

static void cache_lost(browser_t *b)
{
    while (b->depth)
        drop_oldest(b);
    /* No page is left to go back to. */
    home(b, false);
    alert(b, T(CARD));
}

/* Read where the selected link leads. */
static void aim(browser_t *b, uint16_t link)
{
    web_page_t *page = current(b);
    page->link = link;
    b->target[0] = 0;
    if (!link)
        return;
    uint32_t at = page->count * sizeof(web_row_t) + link - 1;
    if (!os_seek(page->file, at) ||
        !memchr(b->target, 0, os_read(page->file, b->target, ADDRESS)) ||
        !starts(b->target, "https://")) {
        b->target[0] = 0;
        cache_lost(b);
    }
}

static void show_rows(browser_t *b)
{
    web_page_t *page = current(b);
    b->mode = READ_VIEW;
    os_typing(false);
    b->target[0] = 0;
    if (page->image)
        return;
    int n = page->count - page->top;
    if (n > VISIBLE)
        n = VISIBLE;
    size_t bytes = n * sizeof(web_row_t);
    web_row_t *rows = b->work.view.row;
    if (!os_seek(page->file, page->top * sizeof(web_row_t)) ||
        os_read(page->file, rows, bytes) != bytes) {
        cache_lost(b);
        return;
    }
    b->work.view.visible = n;
    bool seen = false;
    for (int i = 0; i < n; i++) {
        web_row_t *r = &rows[i];
        r->text[sizeof r->text - 1] = 0;
        size_t size = strlen(r->text);
        if (r->spans > SPANS)
            r->spans = 0;
        for (int k = 0; k < r->spans; k++) {
            if (r->span[k].from > r->span[k].to || r->span[k].to > size)
                r->spans = 0;
            else
                seen = seen || r->span[k].link == page->link;
        }
    }
    /* A link that scrolled away is no longer selected. */
    aim(b, seen ? page->link : 0);
}

static void restore(browser_t *b)
{
    cancel_request(b);
    if (!b->depth || b->was_home) {
        b->mode = HOME_VIEW;
        os_typing(true);
    } else
        show_rows(b);
}

static void request_page(browser_t *b)
{
    os_http_t req = {.url = b->loading.url, .method = "GET", .limit = PIECE_SIZE};
    int e = os_http_stream(&req, PAGE_LIMIT);
    if (e != OS_PENDING) {
        failure(b, e);
        b->about = b->loading.url;
        return;
    }
    b->mode = REQUEST_VIEW;
    b->kind = UNKNOWN_DATA;
    b->received = 0;
}

static void visit(browser_t *b, const char *url, bool search, bool reload)
{
    web_page_t *p = &b->loading;
    *p = (web_page_t){.search = search};
    copy_text(p->url, sizeof p->url, url);
    b->was_home = b->mode == HOME_VIEW;
    b->status = b->hops = 0;
    b->reload = reload;
    os_typing(false);
    request_page(b);
}

/* Whether Enter would search for the text rather than open it. */
static bool is_query(const char *s)
{
    s += strspn(s, " ");
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ')
        n--;
    return s[strcspn(s, " :/?#")] != ':' && !strstr(s, "://") &&
           (memchr(s, ' ', n) || !strchr(s, '.'));
}

static void go(browser_t *b)
{
    char url[ADDRESS];
    b->was_home = true;
    b->status = 0;
    if (b->choice >= 0) {
        if (choice_url(b->choice, url))
            visit(b, url, false, false);
        return;
    }
    char *s = b->field;
    while (*s == ' ')
        s++;
    size_t n = strlen(s);
    while (n && s[n - 1] == ' ')
        s[--n] = 0;
    if (!n)
        return;
    bool search = is_query(s);
    if (search)
        strcpy(url, SEARCH_URL);
    if (!(search ? append_url(url, s, true) : address(url, NULL, s))) {
        alert(b, T(INVALID));
        return;
    }
    visit(b, url, search, false);
}

static void scroll(browser_t *b, int delta)
{
    web_page_t *p = current(b);
    p->top += delta;
    if (p->top > p->count - VISIBLE)
        p->top = p->count - VISIBLE;
    if (p->top < 0)
        p->top = 0;
    show_rows(b);
}

/* The next link on the screen from row `first` on, in the direction of `delta`. With `other_row`
 * the one in the nearest row with another link. 0 when there is none. */
static uint16_t link_beside(browser_t *b, int first, int delta, bool other_row)
{
    const web_row_t *rows = b->work.view.row;
    int count = b->work.view.visible * SPANS, from = -1;
    uint16_t selected = current(b)->link;
    for (int n = 0; n < count; n++) {
        int at = delta > 0 ? n : count - 1 - n, row = at / SPANS;
        if (row < first || at % SPANS >= rows[row].spans)
            continue;
        uint16_t link = rows[row].span[at % SPANS].link;
        if (link == selected)
            from = row;
        else if (!selected || (from >= 0 && (!other_row || row != from)))
            return other_row && rows[row].span[0].link != selected ? rows[row].span[0].link : link;
    }
    return 0;
}

static void commit_page(browser_t *b)
{
    if (b->reload && b->depth)
        release(&b->trail[--b->depth].file);
    if (b->depth == HISTORY)
        drop_oldest(b);
    b->trail[b->depth++] = b->loading;
    b->loading.file = NULL;
    b->was_home = false;
    if (current(b)->body < current(b)->count)
        current(b)->top = current(b)->body;
    scroll(b, 0);
    /* Enter opens the best result at once. */
    if (b->mode == READ_VIEW && current(b)->search)
        aim(b, link_beside(b, 0, 1, false));
}

static void image_start(browser_t *b)
{
    if (b->depth == HISTORY)
        drop_oldest(b);
    b->converted = os_open("", OS_TEMP);
    if (!b->converted) {
        alert(b, T(CARD));
        return;
    }
    b->mode = IMAGE_VIEW;
    if (b->kind == JPEG_DATA)
        jpeg_start(&b->work.jpg, b->loading.file, b->received, b->converted);
    else if (!png_unpacked(&b->work.image.png) ||
             !png_start(&b->work.image.png, &b->work.image.z, b->loading.file, b->packed,
                        b->converted))
        alert(b, T(UNSUPPORTED));
}

static void picture_step(browser_t *b)
{
    if (b->mode == MEASURE_VIEW) {
        size_t got = os_read(b->loading.file, b->piece, PIECE_SIZE);
        b->packed += got;
        if (got < PIECE_SIZE)
            image_start(b);
        return;
    }
    flow_t r = b->kind == JPEG_DATA ? jpeg_step(&b->work.jpg)
                                    : png_step(&b->work.image.png, &b->work.image.z);
    if (r == FAILED)
        alert(b, T(UNSUPPORTED));
    else if (r == ENDED) {
        release(&b->loading.file);
        b->loading.file = b->converted;
        b->converted = NULL;
        b->loading.image = true;
        commit_page(b);
    }
}

static bool begin_body(browser_t *b, const char *type)
{
    if (b->loading.search)
        b->kind = SEARCH_DATA;
    else if (starts(type, "text/plain"))
        b->kind = PLAIN_DATA;
    else if (!*type || starts(type, "text/html") || starts(type, "application/xhtml+xml"))
        b->kind = HTML_DATA;
    else if (starts(type, "image/jpeg"))
        b->kind = JPEG_DATA;
    else if (starts(type, "image/png"))
        b->kind = PNG_DATA;
    else
        return false;
    if (b->kind == PNG_DATA)
        memset(&b->work.image.png, 0, sizeof(png_t));
    else if (b->kind != JPEG_DATA) {
        html_t *h = &b->work.html;
        memset(h, 0, sizeof *h);
        h->page = &b->loading;
        h->plain = b->kind == PLAIN_DATA;
        strcpy(h->base, b->loading.url);
        if (b->kind == SEARCH_DATA) {
            asked(h->page->title, sizeof h->page->title, h->page->url);
            json_start(&h->json, search_event, h);
        }
    }
    return true;
}

static void receive(browser_t *b)
{
    os_http_meta_t meta = {0};
    int n = os_http_read(b->piece, PIECE_SIZE, &meta);
    if (n == OS_PENDING)
        return;
    if (n < 0) {
        failure(b, n);
        return;
    }
    web_page_t *p = &b->loading;
    if (meta.status == 301 || meta.status == 302 || meta.status == 303 || meta.status == 307 ||
        meta.status == 308) {
        /* Web permission returns the validated absolute Location. */
        char url[ADDRESS];
        b->piece[n] = 0;
        if (!n || n >= ADDRESS || ++b->hops > 5 || !starts(b->piece, "https://") ||
            !address(url, NULL, b->piece)) {
            alert(b, T(INVALID));
            return;
        }
        os_cancel();
        strcpy(p->url, url);
        request_page(b);
        return;
    }
    if (meta.status < 200 || meta.status >= 300) {
        b->status = meta.status;
        alert(b, T(FAILED));
        return;
    }
    if (!b->received) {
        if (!begin_body(b, meta.type)) {
            alert(b, T(UNSUPPORTED));
            return;
        }
        /* Leave a fourth file slot free for the system's permission check on each hop. */
        p->file = os_open("", OS_TEMP);
        if (!p->file) {
            alert(b, T(CARD));
            return;
        }
    }
    html_t *h = &b->work.html;
    if (n) {
        b->received += (uint32_t)n;
        if (b->kind == JPEG_DATA) {
            if (!os_write(p->file, b->piece, n))
                alert(b, T(CARD));
        } else if (b->kind == PNG_DATA) {
            if (!png_unpack(&b->work.image.png, (const uint8_t *)b->piece, n, p->file))
                alert(b, b->work.image.png.card ? T(CARD) : T(UNSUPPORTED));
        } else if (b->kind == SEARCH_DATA)
            json_feed(&h->json, b->piece, n);
        else {
            html_feed(h, b->piece, n);
            if (h->error)
                alert(b, T(CARD));
        }
        return;
    }
    if (b->kind == PNG_DATA) {
        b->packed = 0;
        if (!os_seek(p->file, 0))
            alert(b, T(CARD));
        else
            b->mode = MEASURE_VIEW;
    } else if (b->kind == JPEG_DATA)
        image_start(b);
    else if (!html_finish(h))
        alert(b, h->error ? T(CARD) : T(FAILED));
    else if (!p->count)
        alert(b, p->search ? T(NO_RESULTS) : T(EMPTY));
    else
        commit_page(b);
}

static void choose(browser_t *b, int delta)
{
    char url[ADDRESS];
    do {
        b->choice = step(b->choice + 1, delta, STARS + 3) - 1;
    } while (b->choice >= 0 && !choice_url(b->choice, url));
    if (b->choice >= 0) {
        strcpy(b->field, url);
        b->select_all = true;
    } else {
        b->field[0] = 0;
        b->select_all = false;
    }
}

/* Up and Down go to a link when the screen has one that way, and scroll otherwise. So no line
 * passes unseen, and no key is spent on lines that are already there. */
static void walk(browser_t *b, int delta)
{
    bool chosen = delta > 0 || current(b)->link;
    uint16_t link = chosen ? link_beside(b, 0, delta, true) : 0;
    if (link)
        aim(b, link);
    else
        scroll(b, delta);
}

/* Bound every jump, including a long page with no links. */
static void next_link(browser_t *b, int delta)
{
    web_page_t *p = current(b);
    uint16_t link = link_beside(b, 0, delta, false);
    if (link) {
        aim(b, link);
        return;
    }
    int before = p->top, first = 0;
    p->link = 0;
    if (delta < 0) {
        scroll(b, -VISIBLE);
        if (p->top == before)
            return;
    } else if (before + VISIBLE >= p->count) {
        p->top = 0;
        show_rows(b);
    } else {
        scroll(b, VISIBLE);
        first = before + VISIBLE - p->top;
    }
    if (b->mode == READ_VIEW)
        aim(b, link_beside(b, first, delta, false));
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    browser_t *b = app;
    if (k->kind == OS_RELEASE)
        return true;
    int code = lower(k->code);
    if (b->mode == HOME_VIEW) {
        if (k->code == OS_KEY_ESC) {
            if (b->depth) {
                b->was_home = false;
                show_rows(b);
            } else if (*b->field)
                home(b, false);
            else
                return false;
        } else if (k->code == OS_KEY_ENTER && k->kind == OS_PRESS)
            go(b);
        else if (k->code == OS_KEY_RIGHT && b->select_all) {
            b->select_all = false;
            b->choice = -1;
        } else if (k->code == OS_KEY_TAB || arrow(k->code))
            choose(b, k->code == OS_KEY_TAB ? (k->held & OS_SHIFT ? -1 : 1) : arrow(k->code));
        else {
            if (b->select_all && (k->code == OS_KEY_BACKSPACE || os_key_text(k, (char[3]){0})))
                b->field[0] = 0;
            if (edit(b->field, sizeof b->field, k, false)) {
                b->select_all = false;
                b->choice = -1;
            }
        }
        return true;
    }
    if (b->mode != READ_VIEW) {
        if (k->code == OS_KEY_ESC || (b->mode == NOTICE_VIEW && k->code == OS_KEY_ENTER))
            restore(b);
        return true;
    }
    web_page_t *p = current(b);
    if (k->code == OS_KEY_ESC || k->code == OS_KEY_BACKSPACE) {
        release(&p->file);
        if (--b->depth)
            show_rows(b);
        else
            home(b, false);
    } else if (code == 'l' || code == 'n')
        home(b, code == 'l');
    else if (code == 'r' && k->kind == OS_PRESS)
        visit(b, p->url, p->search, true);
    else if (code == 'b' && k->kind == OS_PRESS)
        toggle_bookmark(b);
    else if (!p->image) {
        if (k->code == OS_KEY_ENTER && *b->target && k->kind == OS_PRESS)
            visit(b, b->target, false, false);
        else if (k->code == OS_KEY_TAB)
            next_link(b, k->held & OS_SHIFT ? -1 : 1);
        else if (k->code == OS_KEY_UP || k->code == OS_KEY_DOWN)
            walk(b, arrow(k->code));
        else if (arrow(k->code) || k->code == ' ')
            scroll(b, k->code == ' ' ? VISIBLE : arrow(k->code) * VISIBLE);
    }
    return true;
}


static int words(gfx_surface_t *s, int x, int y, const char *text, int n, os_font_t font, unsigned c)
{
    const gfx_style_t style = {os_font(font), GFX_LEFT, 0, ink(c)};
    return gfx_text(s, x, y, text, n, &style);
}

/* A glass for a search and a globe for an address, 13 px each. */
static void glass(gfx_surface_t *s, double x, double y, unsigned c)
{
    ring(s, x - 1.2, y - 1.2, 4.4, 1.5, c);
    line(s, x + 2.2, y + 2.2, x + 5.4, y + 5.4, 1.8, c);
}

static void globe(gfx_surface_t *s, double x, double y, unsigned c)
{
    static const double across[] = {0, 1.9, 2.8, 1.9, 0}, down[] = {-5.8, -3.6, 0, 3.6, 5.8};
    ring(s, x, y, 5.8, 1.3, c);
    line(s, x - 5.4, y, x + 5.4, y, 1.1, c);
    for (int side = -1; side < 2; side += 2) {
        gfx_point_t p[5];
        for (int i = 0; i < 5; i++)
            p[i] = (gfx_point_t){FX(x + side * across[i]), FX(y + down[i])};
        gfx_polyline(s, p, 5, FX(1.1), ink(c));
    }
}

static void star(gfx_surface_t *s, double x, double y, bool full, unsigned c)
{
    static const double at[][2] = {{0, -6},      {1.7, -2.2}, {5.7, -1.8}, {2.7, 0.9},  {3.5, 4.9},
                                   {0, 2.8},     {-3.5, 4.9}, {-2.7, 0.9}, {-5.7, -1.8}, {-1.7, -2.2},
                                   {0, -6},      {1.7, -2.2}};
    gfx_point_t p[12];
    for (int i = 0; i < 12; i++)
        p[i] = (gfx_point_t){FX(x + at[i][0]), FX(y + at[i][1])};
    if (full)
        gfx_polygon(s, p, 10, ink(c));
    else
        gfx_polyline(s, p, 12, FX(1.1), ink(c));
}

static const char *spoken(const char *url)
{
    return starts(url, "https://") ? site(url) : url;
}

static void address_field(browser_t *b, gfx_surface_t *s)
{
    bool here = b->choice < 0;
    const char *text = b->select_all ? spoken(b->field) : b->field;
    unsigned paper = here ? WHITE : CARD, pen = here ? BLACK : WHITE;
    unsigned sign = here ? 0x555555 : MUTED;
    box(s, 8, 10, 224, 30, 11, paper);
    if (is_query(b->field))
        glass(s, 24, 25, sign);
    else
        globe(s, 24, 25, sign);
    if (here && b->select_all && *text) {
        int w = width(text, Row);
        box(s, 36, 16, (w > 186 ? 186 : w) + 4, 19, 3, LINK);
        fit(38, 30, text, Row, WHITE, 186);
    } else if (*text)
        here ? field(s, 38, 30, text, 188, pen, true) : (void)fit(38, 30, text, Row, pen, 188);
    else {
        fill(s, 38, 16, 2, 18, BLACK);
        fit(43, 30, T(PLACE), Row, 0x6b6b6b, 184);
    }
}

static void front(browser_t *b, gfx_surface_t *s)
{
    clear(s, BLACK);
    address_field(b, s);
    int chosen = -1;
    for (int i = 0; i < b->sites; i++)
        if (b->site[i].item == b->choice)
            chosen = i;
    int first = first_row(chosen < 0 ? 0 : chosen, b->sites, TILES);
    /* A tile more than fits whole, so that its edge says there are others. */
    for (int i = first; i < b->sites && i <= first + TILES; i++) {
        const site_t *t = &b->site[i];
        int x = 12 + (i - first) * (TILE_W + 7), y = 54;
        if (i == chosen) {
            box(s, x - 4, y - 4, TILE_W + 8, TILE_H + 8, 13, WHITE);
            box(s, x - 2, y - 2, TILE_W + 4, TILE_H + 4, 11, BLACK);
        }
        gfx_round_t card = {FX(x), FX(y), FX(TILE_W), FX(TILE_H), FX(9)};
        gfx_round(s, &card, (gfx_ink_t){t->colour, 255});
        const char *end = next_char(t->name);
        char initial[5] = "";
        memcpy(initial, t->name, end - t->name);
        if (*initial >= 'a' && *initial <= 'z')
            *initial -= 32;
        fit(x + 8, y + 23, initial, Title, WHITE, TILE_W - 16);
        fit(x + 8, y + 42, t->name, CaptionB, WHITE, TILE_W - 14);
    }
    fit(12, 126, T(SITES), Caption, MUTED, 110);
    if (*b->field)
        label(s, 228, 126, T(GO), Caption, MUTED, GFX_RIGHT, 110);
}

/* Where the page is from. A selected link shows its destination here, before Enter goes there. */
static void bar(gfx_surface_t *s, const char *url, bool search, const char *target)
{
    char host[ADDRESS];
    int x = LEFT, room = 220;
    if (search) {
        asked(host, sizeof host, url);
        glass(s, x + 5, 10, MUTED);
        x += 17;
        room -= 17;
    } else {
        copy_text(host, sizeof host, spoken(url));
        if (starts(url, "https://"))
            host[strcspn(host, "/?#")] = 0;
    }
    if (!target || !*target) {
        fit(x, 14, host, CaptionB, 0xdddddd, room);
        return;
    }
    const char *to = site(target);
    size_t same = strlen(host);
    /* On the same site only the path is news. */
    if (!search && !strncmp(to, host, same) && to[same] == '/')
        to += same;
    int spare = 212 - x - 13 - width(to, CaptionB);
    x += fit(x, 14, host, Caption, MUTED, spare > 84 ? spare : 84) + 5;
    line(s, x, 6.5, x + 3, 10, 1.3, MUTED);
    line(s, x + 3, 10, x, 13.5, 1.3, MUTED);
    x += 8;
    fit(x, 14, to, CaptionB, WHITE, 212 - x);
}

static void draw_row(gfx_surface_t *s, const web_row_t *r, int y, uint16_t selected)
{
    os_font_t font = face(r->style);
    int x = LEFT + inset(r->style, r->item), base = y + 13, at = 0;
    if (r->bullet)
        circle(s, LEFT + 3, y + 8.5, 1.8, INK);
    for (int i = 0; i <= r->spans; i++) {
        int from = i < r->spans ? r->span[i].from : (int)strlen(r->text);
        if (from > at)
            x += words(s, x, base, r->text + at, from - at, font,
                       r->style == NOTE_TEXT ? QUIET : INK);
        if (i == r->spans)
            break;
        int to = r->span[i].to, w = gfx_text_width(os_font(font), r->text + from, to - from, 0);
        bool on = r->span[i].link == selected;
        int left = x;
        if (r->style == IMAGE_TEXT) {
            /* A small landscape: a frame, a hill and the sun. */
            left = LEFT;
            if (on)
                box(s, left - 3, y, x - left + w + 6, ROW_H, 4, LINK);
            unsigned c = on ? WHITE : LINK, back = on ? LINK : PAPER;
            box(s, left, y + 3, 13, 11, 2.5, c);
            box(s, left + 1.3, y + 4.3, 10.4, 8.4, 1.4, back);
            tri(s, left + 2, y + 12.5, left + 6, y + 7, left + 10.5, y + 12.5, c);
            circle(s, left + 9.3, y + 6.8, 1.2, c);
        } else if (on) {
            /* Leave a comma right after the link readable. */
            char next = r->text[to];
            box(s, left - 2, y, w + (next && next != ' ' ? 2 : 4), ROW_H, 4, LINK);
        }
        words(s, x, base, r->text + from, to - from, font, on ? WHITE : LINK);
        if (!on)
            fill(s, x, base + 2, w, 1, LINK);
        x += w;
        at = to;
    }
}

static void read_view(browser_t *b, gfx_surface_t *s)
{
    web_page_t *p = current(b);
    bool saved = saved_slot(p->url) >= 0;
    clear(s, p->image ? BLACK : PAPER);
    fill(s, 0, 0, GFX_W, BAR, BLACK);
    /* The keys show until somebody starts reading. */
    bool keys = !p->image && !p->link && (!p->top || p->top == p->body);
    bar(s, p->url, p->search, p->image ? NULL : b->target);
    if (keys) {
        int w = width(T(ADDRESS), Caption);
        fill(s, 204 - w - 14, 0, 240, BAR, BLACK);
        words(s, 200 - w, 14, T(ADDRESS), (int)strlen(T(ADDRESS)), Caption, MUTED);
        words(s, 209, 14, "B", 1, Caption, MUTED);
    }
    if (keys || saved)
        star(s, 226, 10.5, saved, saved ? WHITE : MUTED);
    if (p->image) {
        uint16_t *pixels = s->pixels;
        if (!os_seek(p->file, 0) ||
            os_read(p->file, b->work.pixels, sizeof b->work.pixels) != sizeof b->work.pixels) {
            cache_lost(b);
            return;
        }
        const uint16_t *data = b->work.pixels;
        for (int i = 0; i < COVER_H; i++)
            memcpy(pixels + (i + BAR + (GFX_H - BAR - COVER_H) / 2) * GFX_W + (GFX_W - COVER_W) / 2, data + i * COVER_W,
                   COVER_W * 2);
        return;
    }
    /* What is left of the height goes between the blocks. */
    const web_row_t *rows = b->work.view.row;
    int blocks = 0, y = BAR + 3;
    for (int i = 1; i < b->work.view.visible; i++)
        blocks += rows[i].start;
    int gap = blocks > 2 ? 9 / blocks : 4;
    for (int i = 0; i < b->work.view.visible; i++, y += ROW_H) {
        if (i && rows[i].start)
            y += gap;
        draw_row(s, &rows[i], y, p->link);
    }
    if (p->count > VISIBLE) {
        int room = GFX_H - BAR - 6, size = room * VISIBLE / p->count;
        if (size < 8)
            size = 8;
        box(s, 235, BAR + 3 + p->top * (room - size) / (p->count - VISIBLE), 2, size, 1, 0xa6abb1);
    }
}

/* Loading and trouble keep the frame of a page, with the message where its heading goes. */
static void message_page(gfx_surface_t *s, const char *url, bool search, const char *title,
                         const char *detail, const char *keys)
{
    clear(s, PAPER);
    fill(s, 0, 0, GFX_W, BAR, BLACK);
    bar(s, url, search, NULL);
    int y = BAR + 26;
    for (const char *p = title; *p && y < 90; y += 21) {
        size_t n = line_bytes(p, Medium, 220);
        words(s, LEFT, y, p, (int)n, Medium, INK);
        p += n;
        while (*p == ' ' || *p == '\n')
            p++;
    }
    fit(LEFT, y, detail, Small, QUIET, 220);
    fit(LEFT, 126, keys, Caption, QUIET, 220);
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    browser_t *b = app;
    if (b->mode == REQUEST_VIEW)
        receive(b);
    else if (b->mode == IMAGE_VIEW || b->mode == MEASURE_VIEW)
        picture_step(b);
    if (b->mode == HOME_VIEW)
        front(b, s);
    else if (b->mode == READ_VIEW)
        read_view(b, s);
    char detail[20] = "";
    if (b->mode == NOTICE_VIEW) {
        if (b->status)
            snprintf(detail, sizeof detail, "HTTP %d", b->status);
        message_page(s, b->about, starts(b->about, SEARCH_URL), b->notice, detail, T(BACK));
    } else if (b->mode != HOME_VIEW && b->mode != READ_VIEW) {
        if (b->received >= 1024)
            snprintf(detail, sizeof detail, "%d KB", (int)(b->received / 1024));
        message_page(s, b->loading.url, b->loading.search,
                     b->mode == REQUEST_VIEW ? T(LOADING) : T(PICTURE), detail, T(CANCEL));
        /* The length is not known in advance, so the line only says that work goes on. */
        fill(s, (int)(now / 4000 % 300) - 60, BAR - 2, 60, 2, 0x5b9bff);
        return now + 16000;
    }
    return OS_NEVER;
}

const os_app_t app_browser = {SUMIOS_API, sizeof(browser_t), open_app, close_app, key, draw};
