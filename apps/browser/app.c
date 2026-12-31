/* Sumi Browser. A navigation fetches just the selected resource. The three
 * most recent pages live on the SD card only while the app stays open. */
#include "../common/ui.h"
#include "../reader/reader.h"
#include "html.h"

enum { HISTORY = 3, STARS = 6, PIECE_SIZE = 2048, PAGE_LIMIT = 2 << 20 };
enum { HOME_VIEW, REQUEST_VIEW, READ_VIEW, NOTICE_VIEW, MEASURE_VIEW, IMAGE_VIEW };
enum { UNKNOWN_DATA, HTML_DATA, PLAIN_DATA, SEARCH_DATA, PNG_DATA, JPEG_DATA };
enum {
    NIGHT = 0x101c2a,
    PANEL = 0x203447,
    MINT = 0x70edcb,
    DIM = 0xacc4d5,
    IVORY = 0xfff9ea,
    INK = 0x182c3a,
    SEA = 0x006870,
    TINT = 0xb8eddb,
    GOLD = 0xffba70
};

typedef struct {
    web_page_t trail[HISTORY], loading;
    int depth, mode, choice, kind, hops, status;
    uint32_t received, packed;
    char field[ADDRESS], target[ADDRESS], piece[PIECE_SIZE + 1];
    const char *notice;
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

static void home(browser_t *b, bool edit_address)
{
    b->mode = HOME_VIEW;
    b->choice = -1;
    b->select_all = edit_address;
    if (edit_address)
        strcpy(b->field, current(b)->url);
    else
        b->field[0] = 0;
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

static void toggle_bookmark(browser_t *b)
{
    const char *url = current(b)->url;
    int slot = saved_slot(url);
    char name[] = "site0";
    if (slot >= 0) {
        name[4] += (char)slot;
        os_forget(name);
        return;
    }
    char buf[ADDRESS];
    for (int i = 0; i < STARS; i++)
        if (!bookmark(i, buf)) {
            name[4] += (char)i;
            if (!os_save(name, url, strlen(url) + 1))
                alert(b, T(SAVE_FAIL));
            return;
        }
    alert(b, T(FULL));
}

static void cache_lost(browser_t *b)
{
    while (b->depth)
        drop_oldest(b);
    b->field[0] = 0;
    b->choice = -1;
    alert(b, T(CARD));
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
    for (int i = 0; i < n; i++)
        rows[i].text[sizeof rows[i].text - 1] = 0;
    if (page->cursor < page->top || page->cursor >= page->top + n)
        page->cursor = page->top;
    int offset = rows[page->cursor - page->top].link;
    if (offset) {
        uint32_t at = page->count * sizeof(web_row_t) + offset - 1;
        if (!os_seek(page->file, at) ||
            !memchr(b->target, 0, os_read(page->file, b->target, ADDRESS)) ||
            !starts(b->target, "https://")) {
            b->target[0] = 0;
            cache_lost(b);
        }
    }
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

static bool choice_url(int i, char *out);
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
    bool scheme = s[strcspn(s, " :/?#")] == ':';
    bool search = !scheme && !strstr(s, "://") && (strchr(s, ' ') || !strchr(s, '.'));
    if (search)
        strcpy(url, "https://api.mwmbl.org/api/v1/search/?s=");
    if (!(search ? append_url(url, s, true) : address(url, NULL, s))) {
        alert(b, T(INVALID));
        return;
    }
    visit(b, url, search, false);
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
    show_rows(b);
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
            copy_text(h->page->title, sizeof h->page->title, T(RESULTS));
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

static bool choice_url(int i, char *out)
{
    if (i < STARS)
        return bookmark(i, out);
    if (i == STARS || i == STARS + 1) {
        strcpy(out, i == STARS ? "https://news.ycombinator.com/" : "https://example.org/");
        return true;
    }
    return false;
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

static void move_reader(browser_t *b, int delta)
{
    web_page_t *p = current(b);
    int to = p->cursor + delta;
    p->cursor = to < 0 ? 0 : to >= p->count ? p->count - 1 : to;
    if (delta == VISIBLE || delta == -VISIBLE)
        p->top += delta;
    if (p->top > p->count - VISIBLE)
        p->top = p->count - VISIBLE;
    if (p->top < 0)
        p->top = 0;
    if (p->cursor < p->top)
        p->top = p->cursor;
    if (p->cursor >= p->top + VISIBLE)
        p->top = p->cursor - VISIBLE + 1;
    show_rows(b);
}

/* Bound every jump, including a long page with no links. */
static void next_link(browser_t *b)
{
    web_page_t *p = current(b);
    int row = p->cursor - p->top;
    int previous = b->work.view.row[row].link;
    for (int i = row + 1; i < b->work.view.visible; i++) {
        int link = b->work.view.row[i].link;
        if (link && link != previous) {
            move_reader(b, i - row);
            return;
        }
    }
    if (p->top + b->work.view.visible >= p->count) {
        p->top = p->cursor = 0;
        show_rows(b);
    } else {
        p->cursor = p->top + VISIBLE;
        p->top = p->cursor > p->count - VISIBLE ? p->count - VISIBLE : p->cursor;
        show_rows(b);
    }
    if (b->mode == READ_VIEW)
        for (int i = p->cursor - p->top; i < b->work.view.visible; i++)
            if (b->work.view.row[i].link) {
                move_reader(b, i - (p->cursor - p->top));
                break;
            }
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
            next_link(b);
        else if (arrow(k->code) || k->code == ' ') {
            bool page = k->code == OS_KEY_LEFT || k->code == OS_KEY_RIGHT;
            move_reader(b, k->code == ' ' ? VISIBLE : arrow(k->code) * (page ? VISIBLE : 1));
        }
    }
    return true;
}

static void compass(gfx_surface_t *s, int x, int y)
{
    ring(s, x, y, 10, 1.7, MINT);
    tri(s, x + 6, y - 6, x + 2, y + 2, x - 2, y - 2, GOLD);
    tri(s, x - 6, y + 6, x - 2, y - 2, x + 2, y + 2, MINT);
}

static void front(browser_t *b, gfx_surface_t *s)
{
    clear(s, NIGHT);
    compass(s, 21, 19);
    L(39, 25, "Sumi Browser", Medium, WHITE);
    R(228, 24, "HTTPS", CaptionB, MINT);
    box(s, 10, 39, 220, 28, 8, b->select_all ? MINT : IVORY);
    if (b->select_all && *b->field)
        fit(18, 58, starts(b->field, "https://") ? b->field + 8 : b->field, Row, INK, 200);
    else if (*b->field)
        field(s, 18, 58, b->field, 200, INK, true);
    else {
        fill(s, 19, 46, 2, 14, SEA);
        L(26, 58, T(PLACE), Small, 0x516372);
    }
    char target[ADDRESS];
    int choices[STARS + 2], count = 0, selected = -1;
    for (int i = 0; i < STARS + 2; i++)
        if (choice_url(i, target)) {
            if (b->choice == i)
                selected = count;
            choices[count++] = i;
        }
    int first = first_row(selected < 0 ? 0 : selected, count, 2);
    for (int i = 0; i < 2; i++) {
        int item = choices[first + i], y = 84 + i * 19;
        if (!choice_url(item, target))
            continue;
        bool on = b->choice == item;
        if (on)
            box(s, 10, y - 13, 220, 18, 5, PANEL);
        if (item < STARS) {
            fill(s, 16, y - 9, 7, 10, GOLD);
            tri(s, 16, y + 1, 19.5, y - 2, 23, y + 1, on ? PANEL : NIGHT);
        } else {
            line(s, 16, y - 2, 22, y - 8, 1.5, MINT);
            line(s, 17, y - 8, 22, y - 8, 1.5, MINT);
            line(s, 22, y - 8, 22, y - 3, 1.5, MINT);
        }
        fit(31, y, target + 8, CaptionB, on ? MINT : WHITE, 192);
    }
    L(12, 127, T(SITES), Caption, DIM);
    R(228, 127, T(GO), CaptionB, MINT);
}

static void read_view(browser_t *b, gfx_surface_t *s)
{
    web_page_t *p = current(b);
    clear(s, IVORY);
    fill(s, 0, 0, GFX_W, 20, NIGHT);
    char host[ADDRESS];
    copy_text(host, sizeof host, p->url + 8);
    host[strcspn(host, "/?#")] = 0;
    fit(10, 14, host, CaptionB, MINT, 202);
    if (saved_slot(p->url) >= 0) {
        fill(s, 221, 4, 8, 12, GOLD);
        tri(s, 221, 16, 225, 13, 229, 16, NIGHT);
    }
    if (p->image) {
        uint16_t *pixels = s->pixels;
        if (!os_seek(p->file, 0) ||
            os_read(p->file, b->work.pixels, sizeof b->work.pixels) != sizeof b->work.pixels) {
            cache_lost(b);
            return;
        }
        const uint16_t *data = b->work.pixels;
        for (int i = 0; i < COVER_H; i++)
            memcpy(pixels + (i + 24) * GFX_W + 82, data + i * COVER_W, COVER_W * 2);
        L(10, 49, T(PICTURE), CaptionB, SEA);
        L(10, 115, T(BACK), Caption, INK);
        return;
    }
    for (int i = 0; i < b->work.view.visible; i++) {
        web_row_t *row = &b->work.view.row[i];
        int y = 22 + i * 15;
        if (p->top + i == p->cursor) {
            fill(s, 0, y, 235, 15, row->link ? TINT : 0xf2eeDF);
            fill(s, 0, y, 3, 15, row->link ? SEA : 0xd7b892);
        }
        if (row->link)
            tri(s, 7, y + 5, 11, y + 8, 7, y + 11, SEA);
        fit(14, y + 12, row->text, row->style == BODY_TEXT ? Caption : CaptionB,
            row->link ? SEA : INK, 210);
    }
    if (p->count > VISIBLE) {
        int bar = 90 * VISIBLE / p->count;
        if (bar < 5)
            bar = 5;
        int pos = p->top * (90 - bar) / (p->count - VISIBLE);
        fill(s, 236, 22, 2, 90, 0xe5ddd1);
        fill(s, 236, 22 + pos, 2, bar, SEA);
    }
    fill(s, 0, 114, 240, 21, NIGHT);
    if (*b->target)
        fit(10, 129, b->target + 8, CaptionB, MINT, 218);
    else if (p->clipped && p->top + VISIBLE >= p->count)
        L(10, 129, T(CLIPPED), CaptionB, GOLD);
    else {
        L(10, 129, T(ADDRESS), Caption, DIM);
        R(230, 129, T(STAR), Caption, DIM);
    }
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
    if (b->mode == NOTICE_VIEW) {
        clear(s, NIGHT);
        compass(s, 22, 22);
        L(40, 28, "Sumi Browser", Medium, WHITE);
        fit(12, 63, b->notice, width(b->notice, SmallB) <= 216 ? SmallB : CaptionB, GOLD, 216);
        if (b->status) {
            char code[20];
            snprintf(code, sizeof code, "HTTP %d", b->status);
            L(12, 84, code, Mono, DIM);
        }
        L(12, 124, T(BACK), CaptionB, MINT);
    } else if (b->mode != HOME_VIEW && b->mode != READ_VIEW) {
        clear(s, NIGHT);
        compass(s, 22, 22);
        L(40, 28, b->mode == REQUEST_VIEW ? T(LOADING) : T(PICTURE), Medium, WHITE);
        fit(12, 63, b->loading.url + 8, SmallB, MINT, 216);
        fill(s, 12, 79, 216, 3, PANEL);
        fill(s, 12 + (int)(now / 6000 % 176), 79, 40, 3, MINT);
        char size[20];
        snprintf(size, sizeof size, "%d KB", (int)(b->received / 1024));
        L(12, 122, T(CANCEL), Caption, DIM);
        R(228, 122, size, Mono, DIM);
        return now + 16000;
    }
    return OS_NEVER;
}

const os_app_t app_browser = {SUMIOS_API, sizeof(browser_t), open_app, close_app, key, draw};
