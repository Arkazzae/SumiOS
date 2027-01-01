/* Sumi Browser. A page comes first and its pictures follow one at a time, those on the screen
 * before the others. The three most recent pages live on the SD card only while the app stays open.
 * What the reader types into a form never goes there, see form.h and cookie.h. */
#include "../common/ui.h"
#include "decode.h"
#include "html.h"
#include "unpack.h"
/* Nothing behind this runs for each byte of a page. */
#include "js_small.h"

enum { HISTORY = 3, STARS = 6, PIECE_SIZE = 4096, LAY_SIZE = 1024, PAGE_LIMIT = 2 << 20 };
enum { SURVEY_PIECES = 8 }; /* In one draw. */
/* Headers and a form on their way out. The system makes its copy in the memory beside that of the
 * app, and smaller pieces of the answer leave more of it. Even so 4 KB never fit. */
enum { SENT_SIZE = 4096, SENT_PIECE = 3200 };
/* Bytes that one picture, all of a page and an icon may take, and what is too little to try. */
enum {
    PICTURE_LIMIT = 400 << 10,
    PICTURES_LIMIT = 1 << 20,
    ICON_LIMIT = 64 << 10,
    LEAST = 8 << 10
};
/* Pictures load so many rows ahead, and not while somebody presses keys. Microseconds. */
enum { AHEAD = 4 * VISIBLE, BEHIND = VISIBLE, CALM = 250000, FRAME = 16000 };
/* A server that stays silent for so long keeps the other pictures waiting for nothing. */
enum { PATIENCE = 15000000 };
/* A page is asked for, unpacked and looked through when it came compressed, and laid out. */
enum {
    HOME_VIEW,
    REQUEST_VIEW,
    UNPACK_VIEW,
    SURVEY_VIEW,
    LAYOUT_VIEW,
    READ_VIEW,
    NOTICE_VIEW,
    IMAGE_VIEW,
    EDIT_VIEW, /* This and the others are in form_view.h. */
    PICK_VIEW,
    ASK_VIEW,
    COOKIE_VIEW,
};
enum { UNKNOWN_DATA, HTML_DATA, PLAIN_DATA, SEARCH_DATA, PICTURE_DATA, PNG_DATA, JPEG_DATA };
/* What goes on while somebody reads, pictures and then what changes the look of the page. */
enum { IDLE, COMING, MAKING, SHEET, UNPACKING, LAYING };
enum { NONE = -1, ICON = PICTURES };
/* The frame is black like the system and a page is white paper. Blue means one thing, a link. */
enum {
    BLACK = 0x000000,
    CARD = 0x222222,
    MUTED = 0x999999,
    INK = 0x17191c,
    QUIET = 0x62676e,
    LINK = 0x0b57d0,
    EMPTY_BOX = 0xe6e7e7, /* Where a picture is going to be. */
    FAINT = 0x9aa1a9,
};
enum { BAR = 20, ROW_H = 17, LEFT = 10, TILE_W = 92, TILE_H = 50, TILES = 2 };

typedef struct {
    uint8_t item;
    bool icon;
    uint16_t colour;
    char name[32];
} site_t;

/* The icon of a saved site, in a file of its own. */
typedef struct {
    char magic[4];
    uint32_t page; /* The address it belongs to. */
    uint16_t pixels[ICON_SIZE * ICON_SIZE];
} icon_file_t;

/* The HTML of a page becomes its rows, see dress.h. */
typedef struct {
    char piece[LAY_SIZE];
    uint32_t at, left;        /* Of the source that is read now. */
    uint32_t tape, tape_from; /* In the file, see css.h. */
    int8_t round, sheet;
    bool worn, begun; /* worn: in the colours of the site. */
    bool survey;      /* Nothing is known about the page yet. */
    css_t css;
    html_t html;
} lay_t;

/* What goes to the table that runs scripts and comes back from it, see scripts.h. */
typedef struct {
    web_page_t now;
    past_t past[HISTORY - 1];
    jar_t jar;
    typed_t typed;
    int depth;
    uint32_t made; /* Bytes of the page that the scripts made. They begin at `now.end`. */
    uint8_t serial;
    bool left;  /* Somebody pressed Esc. */
    bool again; /* The scripts wait for data. Once it is there they run from their start. */
} kept_t;
_Static_assert(sizeof(kept_t) <= OS_KEPT_MAX, "what the browser takes along");

typedef struct {
    web_page_t now, loading;
    past_t past[HISTORY - 1]; /* Oldest first. */
    int depth;                /* Pages, with the open one. */
    int mode, choice, kind, hops, status;
    uint32_t received, packed;
    uint32_t at; /* In the HTML that is looked through. */
    union {
        char field[ADDRESS];  /* On the start screen. */
        char target[ADDRESS]; /* On a page. */
    };
    const char *notice, *about; /* What went wrong, and the address it went wrong with. */
    os_file_t *converted;
    bool script; /* What comes is for the scripts and no style sheet. */
    bool data;   /* It is no script either but what one asked for. */
    bool select_all, reload, was_home, saved;
    bool zipped; /* What comes is compressed. */
    bool plain; /* Somebody wants no colours of sites. */
    jar_t jar;
    typed_t typed;
    uint8_t serial;
    bool cookies_due;
    bool foreign;   /* Another site led to what is asked for. */
    bool elsewhere; /* The form goes to another host than that of its page. */
    /* The screen: its rows, the pictures of the page and whether it has to be drawn again. */
    web_row_t row[VISIBLE];
    int visible;
    web_picture_t picture[PICTURES];
    bool changed, enough;     /* enough: the rest of a picture is not needed. */
    int8_t job, which, slot;  /* slot: the bookmark that wants its icon. */
    int64_t calm, due, heard; /* heard: when the last piece of a file came. */
    picture_job_t made;
    union {
        struct {
            char piece[PIECE_SIZE + 1];
            union {
                html_t html;
                css_t css; /* A sheet, for the others that it names. */
                struct {
                    drawing_take_t take;
                    photo_watch_t watch;
                } file;
            } to;
        } in;
        unpack_t unpack;
        lay_t lay;
        photo_t photo;
        drawing_t drawing;
        struct {
            uint16_t icon[STARS][ICON_SIZE * ICON_SIZE];
            site_t site[STARS + 2];
            int sites;
        } start;
        icon_file_t icon_file;
        kept_t kept;
        struct {
            char out[SENT_SIZE];
            char window[RECORD_ROOM + 1], text[TYPED], says[sizeof((web_row_t *)0)->text];
            uint16_t option[OPTIONS];
            int options, chosen, room;
            bool shows;
        } form;
    } work;
} browser_t;
_Static_assert(sizeof(browser_t) <= OS_MEMORY_MAX, "browser state");

static web_page_t *current(browser_t *b)
{
    return b->depth ? &b->now : NULL;
}

static void release(os_file_t **f)
{
    if (*f)
        os_close(*f);
    *f = NULL;
}

static void drop_oldest(browser_t *b)
{
    os_file_t *file = b->now.file;
    if (--b->depth) {
        memcpy(&file, b->past->page + offsetof(web_page_t, file), sizeof file);
        memmove(b->past, b->past + 1, (b->depth - 1) * sizeof *b->past);
    } else
        b->now.file = NULL;
    release(&file);
}

enum { NAMES = sizeof(web_page_t) - offsetof(web_page_t, url) };

/* Another page opens over this one. Without room on the card there is no way back to it. */
static void put_behind(browser_t *b)
{
    web_page_t *p = &b->now;
    if (b->depth == HISTORY)
        drop_oldest(b);
    if (os_seek(p->file, p->end) &&
        os_write(p->file, (const char *)p + offsetof(web_page_t, url), NAMES))
        memcpy(&b->past[b->depth - 1], p, sizeof *b->past);
    else
        while (b->depth)
            drop_oldest(b);
}

/* One of the pages behind, 0 for the oldest. */
static bool page_behind(const browser_t *b, int i, web_page_t *out)
{
    char *names = (char *)out + offsetof(web_page_t, url);
    memcpy(out, &b->past[i], sizeof *b->past);
    return os_seek(out->file, out->end) && os_read(out->file, names, NAMES) == NAMES &&
           memchr(out->url, 0, sizeof out->url) && memchr(out->title, 0, sizeof out->title) &&
           starts(out->url, "https://");
}

#include "form_view.h"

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

static void icon_path(char out[24], int slot)
{
    strcpy(out, "/browser/site0.icon");
    out[13] += (char)slot;
}

static bool load_icon(int slot, const char *url, uint16_t *pixels)
{
    char path[24];
    uint32_t head[2] = {0};
    icon_path(path, slot);
    os_file_t *f = os_open(path, OS_READ);
    if (!f)
        return false;
    size_t size = sizeof(((icon_file_t *)0)->pixels);
    bool fine = os_read(f, head, sizeof head) == sizeof head && !memcmp(head, "ICO1", 4) &&
                head[1] == hash(url, strlen(url), HASH_START) &&
                (!pixels || os_read(f, pixels, size) == size);
    os_close(f);
    return fine;
}

static void load_sites(browser_t *b)
{
    char url[ADDRESS];
    b->work.start.sites = 0;
    for (int i = 0; i < STARS + 2; i++) {
        if (!choice_url(i, url))
            continue;
        site_t *t = &b->work.start.site[b->work.start.sites++];
        *t = (site_t){.item = (uint8_t)i, .colour = site_colour(site(url))};
        if (i >= STARS)
            strcpy(t->name, i == STARS ? "Hacker News" : "Example");
        else {
            t->icon = load_icon(i, url, b->work.start.icon[i]);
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

/* Ends what goes on behind the page. What a picture had got so far is lost. */
static void stop_job(browser_t *b)
{
    if (b->job == COMING || b->job == SHEET)
        os_cancel();
    if (b->job == LAYING)
        b->loading.file = NULL; /* It is the one of the page. */
    b->job = IDLE;
}

static void home(browser_t *b, bool edit_address)
{
    stop_job(b);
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

static bool scripts_back(browser_t *b);

static void open_app(void *app, int64_t now)
{
    (void)now;
    ((browser_t *)app)->plain = os_load("plain", &(char){0}, 1);
    if (scripts_back(app))
        return;
    cookies_load(app);
    home(app, false);
}

static void cancel_request(browser_t *b)
{
    stop_job(b);
    if (b->mode == REQUEST_VIEW)
        os_cancel();
    /* A password was for one try. */
    if ((b->mode >= REQUEST_VIEW && b->mode <= LAYOUT_VIEW) || (b->mode == ASK_VIEW && b->hops))
        typed_secrets(&b->typed);
    if (b->loading.file == b->now.file)
        b->loading.file = NULL; /* The same page after its scripts. */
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
    cookies_save(b);
    erase(b, sizeof *b);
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
    char place[] = "site0", name[] = "name0", path[24], buf[ADDRESS];
    if (slot >= 0) {
        place[4] += (char)slot;
        name[4] += (char)slot;
        os_forget(place);
        os_forget(name);
        icon_path(path, slot);
        os_remove(path);
        b->slot = NONE;
        b->saved = false;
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
            char title[sizeof b->work.start.site->name];
            copy_text(title, sizeof title, page->title);
            /* Without a title the tile shows the site. */
            os_save(name, title, *title ? strlen(title) + 1 : 0);
            b->saved = true;
            b->slot = (int8_t)(page->icon ? i : NONE);
            return;
        }
    alert(b, T(FULL));
}

static void cache_lost(browser_t *b)
{
    typed_secrets(&b->typed);
    while (b->depth)
        drop_oldest(b);
    /* No page is left to go back to. */
    home(b, false);
    alert(b, T(CARD));
}

/* An address of the page or a control of a form on it, by its place plus one. */
static bool read_target(const web_page_t *page, uint16_t at, char out[ADDRESS])
{
    bool fine = os_seek(page->file, page->links + at - 1) &&
                memchr(out, 0, os_read(page->file, out, ADDRESS)) &&
                (starts(out, "https://") || is_record(out));
    if (!fine)
        *out = 0;
    return fine;
}

static bool read_address(const web_page_t *page, uint16_t at, char out[ADDRESS])
{
    return read_target(page, at, out) && !is_record(out);
}

/* Read where the selected link leads. */
static void aim(browser_t *b, uint16_t link)
{
    web_page_t *page = current(b);
    page->link = link;
    b->target[0] = 0;
    b->changed = true;
    if (link && !read_target(page, link, b->target))
        cache_lost(b);
}

static bool read_rows(const web_page_t *page, int row, int n, web_row_t *out)
{
    for (int i = 0; i < PARTS && n; i++) {
        const web_part_t *part = &page->part[i];
        if (row >= part->rows) {
            row -= part->rows;
            continue;
        }
        int k = part->rows - row < n ? part->rows - row : n;
        size_t bytes = (size_t)k * sizeof *out;
        if (!os_seek(page->file, page->rows + (uint32_t)(part->from + row) * sizeof *out) ||
            os_read(page->file, out, bytes) != bytes)
            return false;
        out += k;
        n -= k;
        row = 0;
    }
    return !n;
}

/* The card may have been in a computer meanwhile, so nothing in a row is taken on trust. */
static bool good_row(const browser_t *b, web_row_t *r)
{
    r->text[sizeof r->text - 1] = 0;
    size_t size = strlen(r->text);
    if (r->spans > SPANS || r->left >= LINE_W || r->picture > b->now.pictures ||
        (r->picture && r->part >= b->picture[r->picture - 1].rows))
        return false;
    if (r->look >= CSS_LOOKS)
        return false;
    for (int k = 0, at = 0; k < r->spans; at = r->span[k++].to)
        if (r->span[k].from > r->span[k].to || r->span[k].to > size || r->span[k].from < at ||
            r->tone[k] >= CSS_LOOKS)
            return false;
    return true;
}

/* The pictures of a page, with what it has of them. */
static bool pictures_read(const web_page_t *page, web_picture_t *out)
{
    size_t bytes = page->pictures * sizeof *out;
    if (bytes && (!os_seek(page->file, page->table) || os_read(page->file, out, bytes) != bytes))
        return false;
    for (int i = 0; i < page->pictures; i++) {
        const web_picture_t *v = &out[i];
        if (!v->w || v->w > LINE_W || !v->h || v->h > SHOWN_H || v->rows > SHOWN_ROWS ||
            v->row + v->rows > page->count || !v->address)
            return false;
    }
    return true;
}

static void show_rows(browser_t *b)
{
    web_page_t *page = current(b);
    b->mode = READ_VIEW;
    b->changed = true;
    os_typing(false);
    b->target[0] = 0;
    if (page->image)
        return;
    int n = page->count - page->top;
    if (n > VISIBLE)
        n = VISIBLE;
    if (!read_rows(page, page->top, n, b->row)) {
        cache_lost(b);
        return;
    }
    b->visible = n;
    bool seen = false;
    for (int i = 0; i < n; i++) {
        web_row_t *r = &b->row[i];
        if (!good_row(b, r))
            *r = (web_row_t){0};
        for (int k = 0; k < r->spans; k++)
            seen = seen || r->span[k].link == page->link;
    }
    form_rows(b);
    /* A link that scrolled away is no longer selected. */
    aim(b, seen ? page->link : 0);
}

/* A page comes to the screen, with what it has of its pictures. */
static void show_page(browser_t *b)
{
    web_page_t *page = current(b);
    b->calm = 0;
    b->slot = NONE;
    page->still = false;
    int slot = saved_slot(page->url);
    b->saved = slot >= 0;
    if (b->saved && page->icon && !load_icon(slot, page->url, NULL))
        b->slot = (int8_t)slot;
    if (pictures_read(page, b->picture))
        show_rows(b);
    else
        cache_lost(b);
}

static void restore(browser_t *b)
{
    cancel_request(b);
    if (!b->depth || b->was_home) {
        b->mode = HOME_VIEW;
        load_sites(b);
        os_typing(true);
    } else
        show_page(b);
}

static void request_page(browser_t *b)
{
    os_http_t req = {
        .url = b->loading.url, .method = "GET", .limit = PIECE_SIZE, .flags = OS_HTTP_GZIP};
    if (!form_request(b, &req))
        return;
    int e = os_http_stream(&req, PAGE_LIMIT);
    form_wipe(b);
    if (e == OS_TOO_LARGE && b->loading.sent_by) {
        alert(b, T(FORM_LONG));
        return;
    }
    if (e != OS_PENDING) {
        failure(b, e);
        b->about = b->loading.url;
        return;
    }
    b->mode = REQUEST_VIEW;
    b->kind = UNKNOWN_DATA;
    b->received = 0;
    b->zipped = false;
}

static void visit(browser_t *b, const char *url, bool search, bool reload)
{
    web_page_t *p = &b->loading;
    stop_job(b);
    *p = (web_page_t){.search = search};
    copy_text(p->url, sizeof p->url, url);
    b->was_home = b->mode == HOME_VIEW;
    b->status = b->hops = 0;
    b->reload = reload;
    form_visit(b);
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

/* A screen further. A picture that the edge cuts comes whole on the next one. */
static void turn(browser_t *b, int delta)
{
    int by = VISIBLE;
    current(b)->still = false; /* The network may be back. */
    const web_row_t *last = &b->row[b->visible - 1], *first = b->row;
    if (delta > 0 && b->visible == VISIBLE && last->picture &&
        last->part + 1 < b->picture[last->picture - 1].rows)
        by -= 1 + last->part;
    scroll(b, delta * by);
    if (delta < 0 && b->mode == READ_VIEW && first->picture && first->part)
        scroll(b, b->picture[first->picture - 1].rows - first->part);
}

/* A picture is one thing, however many rows it has: only the first of them on the screen counts. */
static int first_span(const browser_t *b, int row)
{
    return b->row[row].picture && b->row[row].part && row ? 1 : 0;
}

/* The next link on the screen from row `first` on, in the direction of `delta`. With `other_row`
 * the one in the nearest row with another link. 0 when there is none. */
static uint16_t link_beside(browser_t *b, int first, int delta, bool other_row)
{
    int count = b->visible * SPANS, from = -1;
    uint16_t selected = current(b)->link;
    for (int n = 0; n < count; n++) {
        int at = delta > 0 ? n : count - 1 - n, row = at / SPANS, start = first_span(b, row);
        const web_row_t *r = &b->row[row];
        if (row < first || at % SPANS < start || at % SPANS >= r->spans)
            continue;
        uint16_t link = r->span[at % SPANS].link, first_link = link;
        if (!link)
            continue; /* Words in a colour of their own. */
        for (int k = at % SPANS - 1; k >= start; k--)
            first_link = r->span[k].link ? r->span[k].link : first_link;
        if (link == selected)
            from = row;
        else if (!selected || (from >= 0 && (!other_row || row != from)))
            return other_row && first_link != selected ? first_link : link;
    }
    return 0;
}

/* Selects a link. A picture moves onto the screen as a whole. */
static void pick(browser_t *b, uint16_t link)
{
    aim(b, link);
    for (int i = 0; link && b->mode == READ_VIEW && i < b->visible; i++) {
        const web_row_t *r = &b->row[i];
        if (!r->picture || r->span[0].link != link)
            continue;
        int from = i - r->part, over = from + b->picture[r->picture - 1].rows - VISIBLE;
        if (from < 0 || over > 0)
            scroll(b, from < 0 ? from : over);
        return;
    }
}

static void commit_page(browser_t *b)
{
    if (b->depth && b->reload) {
        release(&b->now.file);
        b->depth--;
    } else if (b->depth)
        put_behind(b);
    b->now = b->loading;
    b->depth++;
    b->loading.file = NULL;
    b->was_home = false;
    typed_secrets(&b->typed);
    web_page_t *page = current(b);
    page->top = page->body;
    if (page->top > page->count - VISIBLE)
        page->top = page->count > VISIBLE ? page->count - VISIBLE : 0;
    show_page(b);
    /* Enter opens the best result at once. */
    if (b->mode == READ_VIEW && current(b)->search)
        aim(b, link_beside(b, 0, 1, false));
}

/* --- Pictures, those of a page and the one that is open alone --- */

/* A server may say anything about a file, so its first byte decides. */
static int picture_kind(const char *data)
{
    unsigned char first = (unsigned char)*data;
    return first == 0xff ? JPEG_DATA : first == 0x89 ? PNG_DATA : UNKNOWN_DATA;
}

static void take_start(browser_t *b, int kind)
{
    b->kind = kind;
    b->packed = 0;
    b->enough = false;
    memset(&b->work.in.to.file, 0, sizeof b->work.in.to.file);
}

/* Stores a piece of a picture in `f`, after what came before and that from `at` on. False when it
 * is broken or the card is full. */
static bool take(browser_t *b, os_file_t *f, uint32_t at, int n)
{
    const uint8_t *data = (const uint8_t *)b->work.in.piece;
    if (!os_seek(f, at + b->packed))
        return false;
    if (b->kind == JPEG_DATA) {
        b->packed += (uint32_t)n;
        b->enough = photo_watch(&b->work.in.to.file.watch, data, (size_t)n);
        return os_write(f, data, (size_t)n);
    }
    drawing_take_t *t = &b->work.in.to.file.take;
    bool fine = drawing_take(t, data, (size_t)n, f);
    b->packed = t->size;
    b->enough = t->ended;
    return fine;
}

static bool make_start(browser_t *b)
{
    if (b->kind == PNG_DATA)
        return drawing_start(&b->work.drawing, &b->made);
    photo_start(&b->work.photo, &b->made);
    return true;
}

static flow_t make_step(browser_t *b)
{
    return b->kind == PNG_DATA ? drawing_step(&b->work.drawing) : photo_step(&b->work.photo);
}

/* Makes the picture for the whole screen from a file that is there. */
static void image_start(browser_t *b, os_file_t *in, uint32_t from, uint32_t size)
{
    b->converted = os_open("", OS_TEMP);
    if (!b->converted) {
        alert(b, T(CARD));
        return;
    }
    b->mode = IMAGE_VIEW;
    b->made = (picture_job_t){
        .in = in, .out = b->converted, .from = from, .size = size, .w = LARGE_W, .h = LARGE_H};
    b->made.paper = rgb(PAPER);
    if (!make_start(b))
        alert(b, T(UNSUPPORTED));
}

static void image_step(browser_t *b)
{
    flow_t r = make_step(b);
    if (r == FAILED)
        alert(b, T(UNSUPPORTED));
    else if (r == ENDED) {
        release(&b->loading.file);
        b->loading.file = b->converted;
        b->converted = NULL;
        b->loading.image = true;
        b->loading.w = b->made.w;
        b->loading.h = b->made.h;
        b->loading.end = b->made.w * b->made.h * 2u;
        commit_page(b);
    }
}

/* A redirect. Web permission returns the validated absolute Location. */
static bool moved(const os_http_meta_t *meta)
{
    return meta->status == 301 || meta->status == 302 || meta->status == 303 ||
           meta->status == 307 || meta->status == 308;
}

/* Takes the new address. False for one that is no good or one too many. */
static bool follow(browser_t *b, int n, int most)
{
    char url[ADDRESS], *to = b->work.in.piece;
    to[n] = 0;
    if (!n || n >= ADDRESS || ++b->hops > most || !starts(to, "https://") ||
        !address(url, NULL, to))
        return false;
    os_cancel();
    strcpy(b->loading.url, url);
    return true;
}

#include "dress.h"

static bool on_screen(const browser_t *b, const web_picture_t *v)
{
    int top = b->now.top;
    return v->row < top + VISIBLE && v->row + v->rows > top;
}

/* The picture to load next: the nearest one, rather below the screen than above. */
static int wanted(browser_t *b)
{
    const web_page_t *page = current(b);
    int best = NONE, least = AHEAD + 1;
    if (page->image)
        return NONE;
    for (int i = 0; i < page->pictures; i++) {
        const web_picture_t *v = &b->picture[i];
        if (v->state != STALE && (v->state != WAITING || page->still))
            continue;
        int below = v->row - page->top - VISIBLE + 1, above = page->top - v->row - v->rows + 1;
        int far = on_screen(b, v) ? 0 : below > 0 ? below : above <= BEHIND ? above * 2 : AHEAD + 1;
        if (far < least) {
            least = far;
            best = i;
        }
    }
    return b->slot >= 0 && least && !page->still ? ICON : best;
}

static void save_picture(browser_t *b, int i)
{
    web_page_t *page = current(b);
    web_picture_t *v = &b->picture[i];
    if (!os_seek(page->file, page->table + (uint32_t)i * sizeof *v) ||
        !os_write(page->file, v, sizeof *v))
        page->still = true;
    b->changed = b->changed || on_screen(b, v);
}

/* A picture that does not come stays the link it is. */
static void leave_out(browser_t *b)
{
    stop_job(b);
    if (b->which == ICON) {
        current(b)->icon = 0;
        b->slot = NONE;
    } else {
        b->picture[b->which].state = LEFT_OUT;
        save_picture(b, b->which);
    }
}

static void ask(browser_t *b)
{
    web_page_t *page = current(b);
    uint32_t limit = b->which == ICON ? ICON_LIMIT : PICTURE_LIMIT;
    if (limit > PICTURES_LIMIT - page->spent)
        limit = PICTURES_LIMIT - page->spent;
    os_http_t req = {.url = b->loading.url, .method = "GET", .limit = PIECE_SIZE};
    if (b->which != ICON)
        part_cookies(b, &req);
    int e =
        page->spent < PICTURES_LIMIT && limit >= LEAST ? os_http_stream(&req, limit) : OS_TOO_LARGE;
    form_wipe(b);
    b->received = 0;
    if (e == OS_PENDING)
        b->job = COMING;
    else if (e == OS_OFFLINE)
        page->still = true;
    else
        leave_out(b);
}

static void picture_comes(browser_t *b, int64_t now)
{
    web_page_t *page = current(b);
    os_http_meta_t meta = {0};
    int n = os_http_read(b->work.in.piece, PIECE_SIZE, &meta);
    if (n == OS_PENDING) {
        if (now - b->heard > PATIENCE)
            leave_out(b);
        return;
    }
    b->heard = now;
    if (n == OS_OFFLINE) {
        stop_job(b);
        page->still = true;
        return;
    }
    if (moved(&meta)) {
        b->job = IDLE;
        if (follow(b, n, 3))
            ask(b);
        else {
            os_cancel();
            leave_out(b);
        }
        return;
    }
    if (n < 0 || meta.status < 200 || meta.status >= 300) {
        leave_out(b);
        return;
    }
    if (n && !b->received)
        take_start(b, picture_kind(b->work.in.piece));
    b->received += (uint32_t)n;
    page->spent += (uint32_t)n;
    if (!b->received || b->kind == UNKNOWN_DATA || (n && !take(b, page->file, page->end, n))) {
        leave_out(b);
        return;
    }
    if (n && !b->enough)
        return;
    if (n)
        os_cancel();
    bool icon = b->which == ICON;
    const web_picture_t *v = &b->picture[icon ? 0 : b->which];
    b->made = (picture_job_t){.in = page->file,
                              .out = page->file,
                              .from = page->end,
                              .size = b->packed,
                              .to = page->end + b->packed,
                              .w = icon ? ICON_SIZE : v->w,
                              .h = icon ? ICON_SIZE : v->h,
                              .paper = icon ? rgb(PAPER) : v->paper};
    b->job = MAKING;
    if (!make_start(b))
        leave_out(b);
}

/* The page has another colour behind a drawing now. Its pixels take the place of the old ones. */
static void mix_again(browser_t *b)
{
    web_page_t *page = current(b);
    const web_picture_t *v = &b->picture[b->which];
    b->kind = PNG_DATA;
    b->made = (picture_job_t){.in = page->file,
                              .out = page->file,
                              .from = v->file,
                              .size = v->size,
                              .to = v->file + v->size,
                              .w = v->w,
                              .h = v->h,
                              .paper = v->paper};
    b->job = MAKING;
    if (!make_start(b))
        leave_out(b);
}

/* In the middle of a square of paper, as the tile shows it. */
static void save_icon(browser_t *b)
{
    icon_file_t *f = &b->work.icon_file;
    const picture_job_t *m = &b->made;
    web_page_t *page = current(b);
    memcpy(f->magic, "ICO1", 4);
    f->page = hash(page->url, strlen(page->url), HASH_START);
    for (int i = 0; i < ICON_SIZE * ICON_SIZE; i++)
        f->pixels[i] = rgb(PAPER);
    bool fine = os_seek(m->out, m->to);
    for (int y = 0; y < m->h && fine; y++)
        fine =
            os_read(m->out,
                    f->pixels + (y + (ICON_SIZE - m->h) / 2) * ICON_SIZE + (ICON_SIZE - m->w) / 2,
                    m->w * 2u) == m->w * 2u;
    char path[24];
    icon_path(path, b->slot);
    os_make_folder("/browser");
    if (!fine || !replace_file(path, f, sizeof *f))
        page->icon = 0;
    b->slot = NONE;
}

static void picture_step(browser_t *b)
{
    flow_t r = make_step(b);
    if (r == GOES_ON)
        return;
    if (r == FAILED) {
        leave_out(b);
        return;
    }
    b->job = IDLE;
    if (b->which == ICON) {
        save_icon(b);
        return;
    }
    web_page_t *page = current(b);
    web_picture_t *v = &b->picture[b->which];
    const picture_job_t *m = &b->made;
    v->state = b->kind == PNG_DATA ? DRAWING : PHOTO;
    v->w = m->w;
    v->h = m->h;
    v->file = m->from;
    v->size = m->size & 0xfffff;
    uint32_t end = m->to + m->w * m->h * 2u;
    page->end = end > page->end ? end : page->end;
    save_picture(b, b->which);
}

#include "scripts.h"

/* One step of what goes on behind the page. */
static void work_on(browser_t *b, int64_t now)
{
    if (b->job == COMING)
        picture_comes(b, now);
    else if (b->job == MAKING)
        picture_step(b);
    else if (b->job == SHEET)
        sheet_comes(b, now);
    else if (b->job == UNPACKING)
        sheet_unpack(b);
    else if (b->job == LAYING)
        lay_on(b);
    else if (scripts_wanted(b))
        scripts_step(b, now);
    else if (undressed(b))
        dress(b, now);
    else {
        b->which = (int8_t)wanted(b);
        b->hops = 0;
        b->heard = now;
        if (b->which == NONE)
            return;
        if (b->which != ICON && b->picture[b->which].state == STALE) {
            mix_again(b);
            return;
        }
        const web_page_t *page = current(b);
        uint16_t at = b->which == ICON ? page->icon : b->picture[b->which].address;
        if (read_address(page, at, b->loading.url))
            ask(b);
        else
            leave_out(b);
    }
}

/* Enter on a picture shows it alone. One that is there needs no network. */
static bool open_large(browser_t *b)
{
    const web_page_t *page = current(b);
    for (int i = 0; i < page->pictures; i++) {
        const web_picture_t *v = &b->picture[i];
        if (v->address != page->link || v->state < STALE)
            continue;
        stop_job(b);
        b->loading = (web_page_t){0};
        copy_text(b->loading.url, sizeof b->loading.url, b->target);
        b->reload = b->was_home = false;
        b->kind = v->state == PHOTO ? JPEG_DATA : PNG_DATA;
        image_start(b, page->file, v->file, v->size);
        return true;
    }
    return false;
}

static int kind_of(const browser_t *b, const char *type)
{
    if (b->loading.search)
        return SEARCH_DATA;
    if (!*type || starts(type, "text/html") || starts(type, "application/xhtml+xml"))
        return HTML_DATA;
    /* Whatever else is text, and what servers of programs answer with. */
    if (starts(type, "text/") || starts(type, "application/json") || strstr(type, "+json"))
        return PLAIN_DATA;
    return starts(type, "image/") ? PICTURE_DATA : UNKNOWN_DATA;
}

/* The first `n` bytes are there. False for a file that nothing here can show. */
static bool body_start(browser_t *b, int n)
{
    html_t *h = &b->work.in.to.html;
    web_page_t *p = &b->loading;
    if (b->kind == PICTURE_DATA) {
        take_start(b, n ? picture_kind(b->work.in.piece) : UNKNOWN_DATA);
        return b->kind != UNKNOWN_DATA;
    }
    if (b->kind == HTML_DATA) {
        survey_start(h, p);
        return true;
    }
    html_start(h, p);
    p->rows = (p->map + 511) & ~511u;
    h->plain = b->kind == PLAIN_DATA;
    if (b->kind == SEARCH_DATA) {
        asked(p->title, sizeof p->title, p->url);
        json_start(&h->json, search_event, h);
    }
    return true;
}

static void finished(browser_t *b)
{
    web_page_t *p = &b->loading;
    if (p->file == b->now.file) {
        if (scripts_done(b))
            commit_page(b);
        else
            scripts_failed(b);
    } else if (p->count) {
        if (p->frame && p->scripted)
            p->run = WITH_SCRIPTS;
        commit_page(b);
    } else
        alert(b, p->search ? T(NO_RESULTS) : T(EMPTY));
}

/* The next bytes of a page or a picture, and 0 after the last. */
static void body(browser_t *b, int n)
{
    html_t *h = &b->work.in.to.html;
    web_page_t *p = &b->loading;
    if (b->kind == PNG_DATA || b->kind == JPEG_DATA) {
        if (n && !take(b, p->file, p->map, n)) {
            alert(b,
                  b->kind == JPEG_DATA || b->work.in.to.file.take.card ? T(CARD) : T(UNSUPPORTED));
            return;
        }
        if (n && !b->enough)
            return;
        os_cancel();
        if (b->depth == HISTORY)
            drop_oldest(b);
        image_start(b, p->file, p->map, b->packed);
    } else if (n) {
        if (b->kind == SEARCH_DATA)
            json_feed(&h->json, b->work.in.piece, (size_t)n);
        else
            html_feed(h, b->work.in.piece, n);
        if (h->error)
            alert(b, T(CARD));
    } else if (b->kind == HTML_DATA) {
        if (survey_end(h, p) && lay_start(b, !p->vain && !b->plain))
            b->mode = LAYOUT_VIEW;
        else
            alert(b, T(CARD));
    } else if (html_finish(h) == HTML_FAILED)
        alert(b, h->error ? T(CARD) : T(FAILED));
    else
        finished(b);
}

static void receive(browser_t *b)
{
    os_http_meta_t meta = {0};
    int n = form_read(b, &meta);
    if (n == OS_PENDING)
        return;
    if (n < 0) {
        failure(b, n);
        return;
    }
    web_page_t *p = &b->loading;
    if (moved(&meta)) {
        if (!follow(b, n, 5))
            alert(b, T(INVALID));
        else if (!form_moved(b, meta.status))
            request_page(b);
        return;
    }
    if ((meta.status < 200 || meta.status >= 300) && !form_refused(b, meta.status)) {
        b->status = meta.status;
        alert(b, T(FAILED));
        return;
    }
    if (!b->received) {
        b->kind = kind_of(b, meta.type);
        b->zipped = is_gzip(b->work.in.piece, n);
        if (b->kind == UNKNOWN_DATA || (!b->zipped && !body_start(b, n))) {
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
    b->received += (uint32_t)n;
    if (n && (b->zipped || b->kind == HTML_DATA)) {
        if (!os_write(p->file, b->work.in.piece, (size_t)n)) {
            alert(b, T(CARD));
            return;
        }
        p->map += (uint32_t)n;
    }
    if (!b->zipped)
        body(b, n);
    else if (!n) {
        if (unpack_start(&b->work.unpack, p->file, 0, b->received, PAGE_LIMIT))
            b->mode = UNPACK_VIEW;
        else
            alert(b, T(FAILED));
    }
}

static void unpack(browser_t *b)
{
    unpack_t *u = &b->work.unpack;
    web_page_t *p = &b->loading;
    flow_t flow = unpack_step(u);
    if (flow == FAILED)
        alert(b, u->card ? T(CARD) : T(FAILED));
    else if (flow == ENDED) {
        p->source = b->at = b->received;
        p->map = u->to;
        p->cut = u->cut;
        b->mode = SURVEY_VIEW;
        if (b->kind == HTML_DATA)
            lay_survey(b);
    }
}

static void lay_new(browser_t *b);

/* What was unpacked, as if it came now. */
static void look_through(browser_t *b)
{
    web_page_t *p = &b->loading;
    if (b->kind == HTML_DATA) {
        lay_new(b);
        if (b->mode == SURVEY_VIEW && !b->work.lay.survey)
            b->mode = LAYOUT_VIEW;
        return;
    }
    for (int i = 0; i < SURVEY_PIECES && b->mode == SURVEY_VIEW; i++) {
        uint32_t left = p->map - b->at;
        int n = left < PIECE_SIZE ? (int)left : PIECE_SIZE;
        if (n && (!os_seek(p->file, b->at) ||
                  os_read(p->file, b->work.in.piece, (size_t)n) != (size_t)n)) {
            alert(b, T(CARD));
            return;
        }
        if (b->at == p->source && !body_start(b, n)) {
            alert(b, T(UNSUPPORTED));
            return;
        }
        b->at += (uint32_t)n;
        body(b, n);
    }
}

/* The rows of a new page, as far as one draw gets. */
static void lay_new(browser_t *b)
{
    flow_t flow = lay_step(b);
    if (flow == FAILED)
        alert(b, T(CARD));
    else if (flow == ENDED)
        finished(b);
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
        pick(b, link);
    else
        scroll(b, delta);
}

/* Bound every jump, including a long page with no links. */
static void next_link(browser_t *b, int delta)
{
    web_page_t *p = current(b);
    uint16_t link = link_beside(b, 0, delta, false);
    if (link) {
        pick(b, link);
        return;
    }
    int before = p->top, first = 0;
    p->link = 0;
    if (delta < 0) {
        turn(b, -1);
        if (p->top == before)
            return;
    } else if (before + VISIBLE >= p->count) {
        p->top = 0;
        show_rows(b);
    } else {
        turn(b, 1);
        first = before + VISIBLE - p->top;
    }
    if (b->mode == READ_VIEW)
        pick(b, link_beside(b, first, delta, false));
}

static void toggle_colours(browser_t *b)
{
    stop_job(b);
    b->plain = !b->plain;
    if (b->plain)
        os_save("plain", "1", 1);
    else
        os_forget("plain");
    current(b)->still = false;
    b->calm = 0; /* This key asks for work. */
    b->changed = true;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    browser_t *b = app;
    if (k->kind == OS_RELEASE)
        return true;
    b->calm = now + CALM;
    int code = lower(k->code);
    if (b->mode == HOME_VIEW) {
        if (k->code == OS_KEY_ESC) {
            if (b->depth) {
                b->was_home = false;
                show_page(b);
            } else if (*b->field)
                home(b, false);
            else
                return false;
        } else if (k->code == OS_KEY_ENTER && k->kind == OS_PRESS)
            go(b);
        else if (code == 'k' && k->held & OS_CTRL)
            cookies_open(b);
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
    if (b->mode >= EDIT_VIEW) {
        form_key(b, k);
        return true;
    }
    if (b->mode != READ_VIEW) {
        if (k->code == OS_KEY_ESC || (b->mode == NOTICE_VIEW && k->code == OS_KEY_ENTER))
            restore(b);
        return true;
    }
    web_page_t *p = current(b);
    if (k->code == OS_KEY_ESC || k->code == OS_KEY_BACKSPACE) {
        stop_job(b);
        typed_secrets(&b->typed);
        release(&p->file);
        if (!--b->depth)
            home(b, false);
        else if (page_behind(b, b->depth - 1, p))
            show_page(b);
        else
            cache_lost(b);
    } else if (code == 'l' || code == 'n')
        home(b, code == 'l');
    else if (code == 'r' && k->kind == OS_PRESS && p->sent_by)
        form_send(b, true);
    else if (code == 'r' && k->kind == OS_PRESS)
        visit(b, p->url, p->search, true);
    else if (code == 'k' && k->kind == OS_PRESS)
        cookies_open(b);
    else if (code == 'b' && k->kind == OS_PRESS)
        toggle_bookmark(b);
    else if (code == 'c' && p->styled) {
        if (k->kind == OS_PRESS)
            toggle_colours(b);
    } else if (code == 'j' && p->scripted) {
        if (k->kind == OS_PRESS)
            scripts_ask(b);
    } else if (!p->image) {
        if (k->code == OS_KEY_ENTER && *b->target && k->kind == OS_PRESS) {
            if (!form_enter(b) && !open_large(b))
                visit(b, b->target, false, false);
        } else if (k->code == OS_KEY_TAB)
            next_link(b, k->held & OS_SHIFT ? -1 : 1);
        else if (k->code == OS_KEY_UP || k->code == OS_KEY_DOWN)
            walk(b, arrow(k->code));
        else if (arrow(k->code) || k->code == ' ')
            turn(b, k->code == ' ' ? 1 : arrow(k->code));
    }
    return true;
}

static int words(gfx_surface_t *s, int x, int y, const char *text, int n, os_font_t font,
                 unsigned c)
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
    static const double at[][2] = {{0, -6},      {1.7, -2.2},  {5.7, -1.8}, {2.7, 0.9},
                                   {3.5, 4.9},   {0, 2.8},     {-3.5, 4.9}, {-2.7, 0.9},
                                   {-5.7, -1.8}, {-1.7, -2.2}, {0, -6},     {1.7, -2.2}};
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
    int sites = b->work.start.sites;
    for (int i = 0; i < sites; i++)
        if (b->work.start.site[i].item == b->choice)
            chosen = i;
    int first = first_row(chosen < 0 ? 0 : chosen, sites, TILES);
    /* A tile more than fits whole, so that its edge says there are others. */
    for (int i = first; i < sites && i <= first + TILES; i++) {
        const site_t *t = &b->work.start.site[i];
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
        if (t->icon) {
            const gfx_image_t icon = {b->work.start.icon[t->item], ICON_SIZE, ICON_SIZE, ICON_SIZE};
            gfx_image(s, &icon, x + 8, y + 6, FX(5));
        } else
            fit(x + 8, y + 23, initial, Title, WHITE, TILE_W - 16);
        fit(x + 8, y + 42, t->name, CaptionB, WHITE, TILE_W - 14);
    }
    fit(12, 126, T(SITES), Caption, MUTED, 110);
    if (*b->field)
        label(s, 228, 126, T(GO), Caption, MUTED, GFX_RIGHT, 110);
    else if (b->jar.used)
        label(s, 228, 126, T(COOKIE_KEY), Caption, MUTED, GFX_RIGHT, 110);
}

/* Where the page is from. A selected link shows its destination here, before Enter goes there.
 * Returns where the text ends. */
static int bar(gfx_surface_t *s, const char *url, bool search, const char *target, int room)
{
    char host[ADDRESS];
    int x = LEFT;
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
    if (!target || !*target)
        return x + fit(x, 14, host, CaptionB, 0xdddddd, room);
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
    return x + fit(x, 14, to, CaptionB, WHITE, 212 - x);
}

/* A small landscape, 13 by 11: a frame, a hill and the sun. */
static void landscape(gfx_surface_t *s, double x, double y, unsigned c, unsigned back)
{
    box(s, x, y, 13, 11, 2.5, c);
    box(s, x + 1.3, y + 1.3, 10.4, 8.4, 1.4, back);
    tri(s, x + 2, y + 9.5, x + 6, y + 4, x + 10.5, y + 9.5, c);
    circle(s, x + 9.3, y + 3.8, 1.2, c);
}

#include "paint.h"

#include "form_draw.h"

/* A picture in its rows, the first of which is at `y`. Until it is there, a box keeps its place.
 * `ground` is the colour of the page around it. */
static void draw_picture(const browser_t *b, gfx_surface_t *s, const web_picture_t *v, int y,
                         bool on, uint16_t ground)
{
    int w = v->w, h = v->h;
    y += SHOWN_PAD;
    if (on && css_contrast(rgb(LINK), ground) < 2)
        box(s, LEFT - 4, y - 4, w + 8, h + 8, 5, WHITE);
    if (on)
        box(s, LEFT - 3, y - 3, w + 6, h + 6, 4, LINK);
    int from = y < BAR ? BAR - y : 0, to = y + h > GFX_H ? GFX_H - y : h;
    os_file_t *f = b->now.file;
    bool fine = v->state >= STALE && os_seek(f, v->file + v->size + (uint32_t)(from * w * 2));
    for (int i = from; i < to && fine; i++)
        fine = os_read(f, (uint16_t *)s->pixels + (y + i) * GFX_W + LEFT, w * 2u) == w * 2u;
    if (fine)
        return;
    unsigned back = EMPTY_BOX, sign = v->state == LEFT_OUT ? LINK : FAINT;
    if (ground != rgb(PAPER)) {
        uint16_t pen = clear_on(ground), tone = css_blend(ground, pen, 1, 10);
        back = in_full(tone);
        if (v->state != LEFT_OUT)
            sign = in_full(css_blend(ground, pen, 2, 5));
        else if (css_contrast(rgb(LINK), tone) < 3)
            sign = in_full(pen);
    }
    fill(s, LEFT, y, w, h, back);
    if (w >= 20 && h >= 16)
        landscape(s, LEFT + (w - 13) / 2, y + (h - 11) / 2, sign, back);
}

static void draw_row(gfx_surface_t *s, const web_row_t *r, int y, uint16_t selected)
{
    os_font_t font = face(r->style);
    int x = LEFT + (r->left ? r->left : inset(r->style, r->item)), base = y + 13, at = 0;
    bool image = r->style == IMAGE_TEXT;
    unsigned plain = image || r->style == NOTE_TEXT ? QUIET : INK;
    if (image && r->bullet && !r->spans)
        landscape(s, LEFT, y + 3, plain, PAPER); /* A picture of a kind that does not open. */
    else if (r->bullet && !image)
        circle(s, LEFT + 3, y + 8.5, 1.8, INK);
    for (int i = r->picture ? 1 : 0; i <= r->spans; i++) {
        int from = i < r->spans ? r->span[i].from : (int)strlen(r->text);
        if (from > at)
            x += words(s, x, base, r->text + at, from - at, font, plain);
        if (i >= r->spans)
            break;
        int to = r->span[i].to, w = text_width(font, r->text + from, to - from);
        bool on = r->span[i].link == selected;
        if (form_draw(s, r->text + from, to - from, x, y, on, font, rgb(PAPER), NULL)) {
            x += w;
            at = to;
            continue;
        }
        if (image) {
            int left = r->bullet ? LEFT : x;
            if (on)
                box(s, left - 3, y, x - left + w + 6, ROW_H, 4, LINK);
            if (r->bullet)
                landscape(s, left, y + 3, on ? WHITE : LINK, on ? LINK : PAPER);
        } else if (on) {
            /* Leave a comma right after the link readable. */
            char next = r->text[to];
            box(s, x - 2, y, w + (next && next != ' ' ? 2 : 4), ROW_H, 4, LINK);
        }
        words(s, x, base, r->text + from, to - from, font, on ? WHITE : LINK);
        if (!on)
            fill(s, x, base + 2, w, 1, LINK);
        x += w;
        at = to;
    }
}

/* A picture alone has the whole screen. */
static void image_view(browser_t *b, gfx_surface_t *s)
{
    const web_page_t *p = current(b);
    int w = p->w, h = p->h, x = (GFX_W - w) / 2, y = (GFX_H - h) / 2;
    clear(s, BLACK);
    bool fine = os_seek(p->file, 0);
    for (int i = 0; i < h && fine; i++)
        fine = os_read(p->file, (uint16_t *)s->pixels + (y + i) * GFX_W + x, w * 2u) == w * 2u;
    if (!fine)
        cache_lost(b);
    else if (b->saved) {
        circle(s, 226, 12, 9, BLACK);
        star(s, 226, 12, true, WHITE);
    }
}

static void read_view(browser_t *b, gfx_surface_t *s)
{
    web_page_t *p = current(b);
    if (p->image) {
        image_view(b, s);
        return;
    }
    css_look_t look[CSS_LOOKS];
    bool own = p->worn;
    if (own && !looks_read(p, look)) {
        cache_lost(b);
        return;
    }
    int at[VISIBLE], gap = place_rows(b, at);
    if (own)
        draw_grounds(b, s, look, at, gap);
    else
        clear(s, PAPER);
    for (int i = 0; i < b->visible; i++) {
        const web_row_t *r = &b->row[i];
        if (r->picture && !first_span(b, i))
            draw_picture(b, s, &b->picture[r->picture - 1], at[i] - r->part * ROW_H,
                         p->link && r->span[0].link == p->link, own ? r->ground : rgb(PAPER));
    }
    for (int i = 0; i < b->visible; i++)
        if (own)
            styled_row(s, &b->row[i], look, at[i], p->link);
        else
            draw_row(s, &b->row[i], at[i], p->link);
    if (p->count > VISIBLE) {
        int room = GFX_H - BAR - 6, size = room * VISIBLE / p->count;
        if (size < 8)
            size = 8;
        unsigned tone =
            own ? in_full(css_blend(look->paper, clear_on(look->paper), 2, 5)) : 0xa6abb1;
        box(s, 235, BAR + 3 + p->top * (room - size) / (p->count - VISIBLE), 2, size, 1, tone);
    }
    fill(s, 0, 0, GFX_W, BAR, BLACK);
    /* The keys show until somebody starts reading. */
    bool keys = !p->link && (!p->top || p->top == p->body);
    char leads[ADDRESS];
    int edge = !keys ? 240 : p->styled ? COLOURS_X - 10 : 200, room = edge - LEFT, w = 0;
    bool kept = keys && jar_count(&b->jar, site_of(host_of(p->url)));
    if (kept)
        room -= COOKIE_W;
    else if (keys && !p->styled)
        room -= 20 + (w = width(T(ADDRESS), Caption));
    int end = bar(s, p->url, p->search, form_leads(b->target, leads), keys ? room : 220);
    if (kept) {
        cookie_sign(s, edge);
        edge -= COOKIE_W;
    }
    if (keys && p->styled)
        look_key(s, !b->plain);
    w = width(T(ADDRESS), Caption);
    if (keys && end + 10 <= edge - w)
        words(s, edge - w, 14, T(ADDRESS), (int)strlen(T(ADDRESS)), Caption, MUTED);
    if (keys)
        words(s, 209, 14, "B", 1, Caption, MUTED);
    if (keys || b->saved)
        star(s, 226, 10.5, b->saved, b->saved ? WHITE : MUTED);
}

/* Loading and trouble keep the frame of a page, with the message where its heading goes. */
static void message_page(gfx_surface_t *s, const char *url, bool search, const char *title,
                         const char *detail, const char *keys)
{
    clear(s, PAPER);
    fill(s, 0, 0, GFX_W, BAR, BLACK);
    bar(s, url, search, NULL, 220);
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

/* The length is not known in advance, so the line only says that work goes on. */
static void busy_line(gfx_surface_t *s, int64_t now)
{
    fill(s, 0, BAR - 2, GFX_W, 2, BLACK);
    fill(s, (int)(now / 4000 % 300) - 60, BAR - 2, 60, 2, 0x5b9bff);
}

/* How many scripts of the page are there, at its lower edge. */
static void scripts_count(const browser_t *b, gfx_surface_t *s)
{
    enum { H = 18 };
    char text[32];
    int n = b->now.named
                ? snprintf(text, sizeof text, "JavaScript %d/%d", b->now.asked, b->now.named)
                : snprintf(text, sizeof text, "JavaScript");
    fill(s, 0, GFX_H - H, width(text, Caption) + 2 * LEFT, H, BLACK);
    words(s, LEFT, GFX_H - 5, text, n, Caption, WHITE);
}

/* Draws the page when it has changed and lets its pictures load in between. */
static int64_t reading(browser_t *b, gfx_surface_t *s, int64_t now)
{
    /* Sooner than asked means a key, or something that covered the screen. */
    bool all = b->changed || now < b->due, busy = b->job >= SHEET;
    if (!all && now >= b->calm)
        work_on(b, now);
    if (b->mode != READ_VIEW || !b->depth) /* Its scripts run elsewhere. */
        return OS_NEVER;
    bool still_busy = b->job >= SHEET;
    if (all || b->changed || (busy && !still_busy))
        read_view(b, s);
    b->changed = false;
    b->due = OS_NEVER;
    if (b->mode != READ_VIEW)
        return b->due;
    if (still_busy)
        busy_line(s, now);
    if (scripts_wanted(b))
        scripts_count(b, s);
    if (b->job != IDLE || scripts_wanted(b) || undressed(b) || wanted(b) != NONE) {
        b->due = b->job >= UNPACKING ? now + 1 : now + FRAME;
        if (b->due < b->calm)
            b->due = b->calm;
    }
    return b->due;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    browser_t *b = app;
    if (b->mode == REQUEST_VIEW)
        receive(b);
    else if (b->mode == UNPACK_VIEW)
        unpack(b);
    else if (b->mode == SURVEY_VIEW)
        look_through(b);
    else if (b->mode == IMAGE_VIEW)
        image_step(b);
    if (b->mode == LAYOUT_VIEW)
        lay_new(b);
    if (b->mode == HOME_VIEW)
        front(b, s);
    else if (b->mode == READ_VIEW) {
        int64_t next = reading(b, s, now);
        if (b->mode == READ_VIEW)
            return next;
    }
    char detail[20] = "";
    if (form_screen(b, s))
        return OS_NEVER;
    if (b->mode == NOTICE_VIEW) {
        if (b->status)
            snprintf(detail, sizeof detail, "HTTP %d", b->status);
        message_page(s, b->about, starts(b->about, SEARCH_URL), b->notice, detail, T(BACK));
    } else if (b->mode == IMAGE_VIEW && !b->loading.file) {
        /* From the page itself, which stays on the screen for the moment that it takes. */
        busy_line(s, now);
        return now + FRAME;
    } else if (b->mode != HOME_VIEW) {
        if (b->received >= 1024)
            snprintf(detail, sizeof detail, "%d KB", (int)(b->received / 1024));
        message_page(s, b->loading.url, b->loading.search,
                     b->mode == IMAGE_VIEW ? T(PICTURE) : T(LOADING), detail, T(CANCEL));
        busy_line(s, now);
        /* Only the network and a picture take their time. */
        return b->mode == REQUEST_VIEW || b->mode == IMAGE_VIEW ? now + FRAME : now + 1;
    }
    return OS_NEVER;
}

const os_app_t app_browser = {SUMIOS_API, sizeof(browser_t), open_app, close_app, key, draw};

#include "running.h"
