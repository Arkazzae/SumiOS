/* Reader: books in EPUB and TXT from /books on the card.
 *
 * The shelf shows the covers, the book screen its title and how far it was read, the page six
 * lines of text, and the contents its chapters. A book is converted the first time it is opened,
 * see job.c, and from then on every page is read straight from the card. */
#include <stdio.h>
#include <string.h>

#include "app.h"
#include "scene.h"
#include "text.h"

enum {
    SAVE_AFTER = 2000000, /* The place is saved this long after the last page turn. */
    RETRY = 2000000,      /* Without a card, the shelf looks again this often. */
    STATE_VERSION = 1,
    PLACE_VERSION = 1,
    TOC_RECORD = 4 + ENTRY_TITLE,
    ROWS = 4,
};

typedef struct {
    uint8_t version, screen;
    char name[OS_NAME_MAX + 1];
} state_t;

typedef struct {
    uint8_t version;
    uint32_t offset, check;
} place_t;

static const char *say(text_t id)
{
    return text_in(os_language(), id);
}

static void text_at(gfx_surface_t *s, int x, int y, const char *t, os_font_t font, uint16_t ink,
                    gfx_align_t align)
{
    gfx_style_t style = {os_font(font), align, 0, {ink, 255}};
    gfx_text(s, x, y, t, strlen(t), &style);
}

static void text_cut(gfx_surface_t *s, int x, int y, const char *t, int width, os_font_t font,
                     uint16_t ink)
{
    gfx_style_t style = {os_font(font), GFX_LEFT, 0, {ink, 255}};
    gfx_text_ellipsis(s, x, y, t, strlen(t), width, &style);
}

static void round_rect(gfx_surface_t *s, int x, int y, int w, int h, int r, uint16_t ink)
{
    gfx_round_t box = {GFX_FX(x), GFX_FX(y), GFX_FX(w), GFX_FX(h), GFX_FX(r)};
    gfx_round(s, &box, (gfx_ink_t){ink, 255});
}

/* --- Files of the open book --- */

static os_file_t *open_cache(uint32_t book, const char *name)
{
    char path[PATH_MAX_];
    cache_path(path, book, name);
    return os_open(path, OS_READ);
}

static bool number_at(os_file_t *f, uint32_t at, uint32_t *out)
{
    return os_seek(f, at) && os_read(f, out, 4) == 4;
}

/* A number from a file of numbers, such as the start of a page. */
static bool read_number(uint32_t book, const char *name, uint32_t index, uint32_t stride,
                        uint32_t *out)
{
    os_file_t *f = open_cache(book, name);
    bool ok = f && number_at(f, index * stride, out);
    if (f)
        os_close(f);
    return ok;
}

/* The last of `count` sorted numbers that is below `limit`, or -1. */
static int32_t last_below(uint32_t book, const char *name, uint32_t count, uint32_t stride,
                          uint32_t limit)
{
    int32_t lo = 0, hi = (int32_t)count - 1, found = -1;
    os_file_t *f = open_cache(book, name);
    uint32_t v;
    while (f && lo <= hi) {
        int32_t mid = (lo + hi) / 2;
        if (!number_at(f, (uint32_t)mid * stride, &v))
            break;
        if (v < limit) {
            found = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    if (f)
        os_close(f);
    return found;
}

static uint32_t page_start(app_t *a, uint32_t page)
{
    uint32_t v = 0;
    if (page >= a->info.pages)
        return a->info.text_size;
    read_number(a->book, "pages", page, 4, &v);
    return v < a->info.text_size ? v : a->info.text_size;
}

/* The chapter of the page on the screen: the last one that starts before the next page. */
static void find_chapter(app_t *a)
{
    uint32_t end = page_start(a, a->page + 1);
    a->chapter = (uint16_t)(last_below(a->book, "toc", a->info.chapters, TOC_RECORD, end) + 1);
}

static void go_to_offset(app_t *a, uint32_t offset)
{
    int32_t page = last_below(a->book, "pages", a->info.pages, 4, offset + 1);
    a->page = page < 0 ? 0 : (uint32_t)page;
    a->offset = page_start(a, a->page);
    find_chapter(a);
}

static void place_save(app_t *a)
{
    char path[PATH_MAX_];
    a->place_dirty = false;
    if (!read_number(a->book, "pages", a->page, 4, &a->offset))
        return; /* The place saved before is better than a wrong one. */
    place_t p = {PLACE_VERSION, a->offset, 0};
    p.check = sum(&p, offsetof(place_t, check));
    cache_path(path, a->book, "place");
    if (replace_file(path, &p, sizeof p))
        a->started = true;
}

static void place_load(app_t *a)
{
    char path[PATH_MAX_];
    place_t p;
    cache_path(path, a->book, "place");
    a->started = load_file(path, &p, sizeof p) && p.version == PLACE_VERSION &&
                 p.check == sum(&p, offsetof(place_t, check));
    go_to_offset(a, a->started ? p.offset : 0);
}

/* --- Moving between screens --- */

static void to_shelf(app_t *a, trouble_t why)
{
    if (a->converting)
        job_stop(&a->work.job);
    a->converting = false;
    if (a->place_dirty)
        place_save(a);
    bool scanned = a->scan == SCAN_DONE;
    shelf_start(a);
    a->scan = scanned ? SCAN_LOAD : SCAN_START;
    a->notice = why;
    a->screen = SHELF;
    a->redraw = true;
}

static void to_screen(app_t *a, uint8_t screen)
{
    if (a->place_dirty && screen != PAGE)
        place_save(a);
    a->screen = screen;
    a->redraw = true;
}

/* Whether the files of a ready book are all there, each as long as the book says. */
static bool cache_whole(app_t *a)
{
    static const char *const names[] = {"text", "pages", "toc"};
    uint32_t sizes[] = {a->info.text_size, a->info.pages * 4,
                        (uint32_t)a->info.chapters * TOC_RECORD};
    for (int i = 0; i < 3; i++) {
        char path[PATH_MAX_];
        os_entry_t e;
        if (!sizes[i])
            continue; /* A book without chapters may have no file of them. */
        cache_path(path, a->book, names[i]);
        if (!os_look(path, &e) || e.folder || e.size < sizes[i])
            return false;
    }
    return true;
}

/* Opens the book in a->name: ready, to be converted, or one that cannot be read. */
static void book_enter(app_t *a, const char *given)
{
    char local[PATH_MAX_ + 8];
    os_entry_t e;
    snprintf(local, sizeof local, "/books/%s", a->name);
    const char *path = given ? given : local;
    /* Preserve existing places in /books. Elsewhere two books may share a name. */
    const char *source = strcmp(path, local) ? path : a->name;
    a->book = hash(source, strlen(source), HASH_START);
    a->screen = BOOK;
    a->redraw = true;
    /* Nothing of the book that was open before. */
    a->started = false;
    a->page = a->offset = 0;
    a->chapter = 0;
    if (!os_look(path, &e)) {
        to_shelf(a, os_error() == OS_NO_CARD ? NO_CARD : BROKEN);
        return;
    }
    bool known =
        info_load(a->book, &a->info) && a->info.size == e.size && a->info.date == e.changed;
    /* Older TXT caches assumed Windows-1250. Keep EPUBs and saved reading positions. */
    bool txt;
    if (known && is_book(a->name, &txt) && txt && a->info.version != TXT_VERSION)
        known = false;
    if (known && a->info.trouble != FINE) {
        to_shelf(a, (trouble_t)a->info.trouble);
        return;
    }
    if (known && a->info.stage == STAGE_READY) {
        if (cache_whole(a)) {
            place_load(a);
            return;
        }
        if (os_error() == OS_NO_CARD) {
            to_shelf(a, NO_CARD);
            return;
        }
        /* A file of the book is gone or cut short: it is prepared again. */
        char info[PATH_MAX_];
        cache_path(info, a->book, "info");
        os_remove(info);
        known = false;
    }
    if (!known) {
        memset(&a->info, 0, sizeof a->info);
        title_from_name(a->info.title, sizeof a->info.title, a->name);
    }
    job_start(&a->work.job, source, a->book, JOB_FULL);
    a->converting = true;
}

static void open_chosen(app_t *a)
{
    if (a->scan != SCAN_DONE || !a->count)
        return;
    if (!shelf_name(a, a->chosen, a->name)) {
        a->notice = os_error() == OS_NO_CARD ? NO_CARD : BROKEN;
        a->redraw = true;
        return;
    }
    if (a->about)
        job_stop(&a->work.job);
    a->about = false;
    if (a->shelf_dirty)
        shelf_save(a);
    book_enter(a, NULL);
}

static void conversion_ended(app_t *a)
{
    job_t *j = &a->work.job;
    a->converting = false;
    if (j->trouble != FINE) {
        to_shelf(a, j->trouble);
        return;
    }
    info_load(a->book, &a->info);
    place_load(a);
    a->redraw = true;
}

/* --- The app --- */

static void open(void *app, int64_t now)
{
    app_t *a = app;
    state_t st;
    (void)now;
    a->screen = SHELF;
    shelf_start(a);
    char path[OS_PATH_MAX + 1];
    if (os_opened(path, sizeof path)) {
        const char *leaf = strrchr(path, '/');
        bool txt;
        if (leaf && strlen(leaf + 1) <= OS_NAME_MAX && is_book(leaf + 1, &txt)) {
            a->handed = true;
            strcpy(a->name, leaf + 1);
            book_enter(a, path);
            return;
        }
    }
    if (os_load("state", &st, sizeof st) == sizeof st && st.version == STATE_VERSION &&
        st.screen > SHELF && st.screen <= CONTENTS) {
        st.name[OS_NAME_MAX] = 0;
        bool txt;
        if (is_book(st.name, &txt) && !strchr(st.name, '/')) {
            strcpy(a->name, st.name);
            book_enter(a, NULL);
            if (a->screen == BOOK && !a->converting && st.screen != BOOK)
                a->screen = PAGE;
        }
    }
    a->redraw = true;
}

static void close(void *app)
{
    app_t *a = app;
    state_t st;
    memset(&st, 0, sizeof st);
    if (a->converting || a->about)
        job_stop(&a->work.job);
    if (a->place_dirty)
        place_save(a);
    if (a->folder)
        os_folder_close(a->folder);
    if (a->names)
        os_close(a->names);
    if (a->screen == SHELF && a->scan == SCAN_DONE && a->shelf_dirty)
        shelf_save(a);
    if (a->handed)
        return; /* Keep what was open when Reader itself was last used. */
    st.version = STATE_VERSION;
    st.screen = a->screen == SHELF || a->converting ? SHELF : a->screen;
    strcpy(st.name, a->name);
    os_save("state", &st, sizeof st);
}

static bool move(app_t *a, int by)
{
    if (a->screen == SHELF) {
        int to = a->chosen + by;
        if (to < 0 || to >= a->count)
            return true;
        a->chosen = (uint16_t)to;
        a->notice = FINE;
        /* Each cover is drawn again over the old one, with no blank screen between. */
        a->drawn = 0;
        a->needs_about = 0;
        return true;
    } else if (a->screen == PAGE) {
        int64_t to = (int64_t)a->page + by;
        if (to < 0 || to >= a->info.pages)
            return true;
        a->page = (uint32_t)to; /* The page is read when it is drawn, its chapter when needed. */
        a->place_dirty = true;
    } else if (a->screen == CONTENTS) {
        int chosen = (int)a->chapter + by;
        if (chosen < 0 || chosen >= a->info.chapters)
            return true;
        a->chapter = (uint16_t)chosen;
        if (a->chapter < a->top)
            a->top = a->chapter;
        if (a->chapter >= a->top + ROWS)
            a->top = (uint16_t)(a->chapter - ROWS + 1);
        return true; /* draw_contents sees what moved. */
    }
    a->redraw = true;
    return true;
}

static void open_contents(app_t *a, uint8_t back)
{
    a->back = back;
    find_chapter(a);
    a->chapter = a->chapter ? (uint16_t)(a->chapter - 1) : 0;
    a->top = a->chapter >= ROWS - 1 ? (uint16_t)(a->chapter - (ROWS - 1)) : 0;
    to_screen(a, CONTENTS);
}

static void close_contents(app_t *a)
{
    find_chapter(a);
    to_screen(a, a->back);
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    app_t *a = app;
    unsigned c = k->code;
    if (k->kind == OS_RELEASE)
        return c != OS_KEY_ESC || a->screen != SHELF;
    bool repeat = k->kind == OS_REPEAT;
    if (a->handed && c == OS_KEY_ESC && a->screen != CONTENTS)
        return false;
    switch (a->screen) {
    case SHELF:
        if (c == OS_KEY_LEFT || c == OS_KEY_RIGHT)
            return move(a, c == OS_KEY_LEFT ? -1 : 1);
        if (c == OS_KEY_ENTER && !repeat)
            open_chosen(a);
        return c != OS_KEY_ESC;
    case BOOK:
        if (c == OS_KEY_ESC && !repeat)
            to_shelf(a, FINE);
        else if (c == OS_KEY_ENTER && !a->converting && !repeat)
            to_screen(a, PAGE);
        else if (c == OS_KEY_TAB && !a->converting && !repeat)
            open_contents(a, BOOK);
        return true;
    case PAGE:
        if (c == ' ' || c == OS_KEY_RIGHT || c == OS_KEY_DOWN)
            move(a, 1);
        else if (c == OS_KEY_LEFT || c == OS_KEY_UP)
            move(a, -1);
        else if (c == OS_KEY_TAB && !repeat)
            open_contents(a, PAGE);
        else if (c == OS_KEY_ESC && !repeat) {
            find_chapter(a);
            to_screen(a, BOOK);
        }
        a->turned = now;
        return true;
    case CONTENTS:
        if (c == OS_KEY_UP || c == OS_KEY_DOWN) {
            move(a, c == OS_KEY_UP ? -1 : 1);
        } else if (c == OS_KEY_ENTER && !repeat && a->info.chapters) {
            uint32_t at;
            if (read_number(a->book, "toc", a->chapter, TOC_RECORD, &at)) {
                go_to_offset(a, at);
                a->place_dirty = true;
                a->turned = now;
                to_screen(a, PAGE);
            }
        } else if ((c == OS_KEY_ESC || c == OS_KEY_TAB) && !repeat) {
            close_contents(a);
        }
        return true;
    }
    return false;
}

/* --- Drawing --- */

static const char *trouble_text(trouble_t t)
{
    return say(t == LOCKED      ? TEXT_LOCKED
               : t == NO_CARD   ? TEXT_NO_CARD
               : t == CARD_FULL ? TEXT_CARD_FULL
                                : TEXT_BROKEN);
}

static void percent_text(char *out, size_t size, uint32_t permille)
{
    snprintf(out, size, "%lu%%", (unsigned long)(permille / 10));
}

/* Whether the file of entry `i` is still the one that `info` describes. */
static bool same_file(app_t *a, uint16_t i, const info_t *info)
{
    char name[OS_NAME_MAX + 1], path[PATH_MAX_ + 8];
    os_entry_t e;
    if (!shelf_name(a, i, name))
        return true;
    snprintf(path, sizeof path, "/books/%s", name);
    return !os_look(path, &e) || (e.size == info->size && e.changed == info->date);
}

/* One cover of the shelf, and under the chosen one its title. */
static void draw_slot(app_t *a, gfx_surface_t *s, int slot)
{
    static const int16_t x[] = {12, 90, 147, 204};
    colours_t k = colours();
    int w = slot ? 50 : 68, h = slot ? 71 : 96, y = slot ? 33 : 8;
    gfx_rect(s, x[slot], y, w, h, (gfx_ink_t){k.paper, 255});
    uint16_t i = (uint16_t)(a->chosen + slot);
    if (i >= a->count)
        return;
    const shelf_entry_t *e = &a->work.job.t.shelf[i];
    info_t info;
    char name[OS_NAME_MAX + 1] = "";
    bool known = info_load(e->book, &info);
    bool txt;
    if (!known || !info.title[0]) {
        shelf_name(a, i, name);
        if (!known && is_book(name, &txt) && !txt && a->notice != NO_CARD && a->notice != CARD_FULL)
            a->needs_about |= (uint8_t)(1 << slot);
    }
    draw_cover(a, s, e->book, known ? &info : NULL, name, x[slot], y, w, h, slot ? 3 : 4);
    if (slot)
        return;
    gfx_rect(s, 0, 108, GFX_W, GFX_ROWS - 108, (gfx_ink_t){k.paper, 255});
    trouble_t t = a->notice != FINE ? a->notice : known ? (trouble_t)info.trouble : FINE;
    if (a->notice == FINE && t != FINE && !same_file(a, i, &info))
        t = FINE; /* The file changed since: it may read now. */
    if (t != FINE) {
        text_cut(s, 12, 124, trouble_text(t), 216, OS_FONT_15_BOLD, k.ink);
        return;
    }
    char title[TITLE_MAX], pct[16] = "";
    if (known && info.title[0])
        strcpy(title, info.title);
    else
        title_from_name(title, sizeof title, name);
    int room = 216;
    if (e->progress != UINT16_MAX) {
        percent_text(pct, sizeof pct, e->progress);
        text_at(s, 228, 124, pct, OS_FONT_15_BOLD, k.ink, GFX_RIGHT);
        room -= gfx_text_width(os_font(OS_FONT_15_BOLD), pct, strlen(pct), 0) + 12;
    }
    text_cut(s, 12, 124, title, room, OS_FONT_15_BOLD, k.ink);
}

/* The light pass for a cover on the screen whose book was never opened: title, author. */
static void about_step(app_t *a)
{
    job_t *j = &a->work.job;
    if (!a->about) {
        char name[OS_NAME_MAX + 1];
        int slot = 0;
        while (slot < SLOTS && !(a->needs_about & 1 << slot))
            slot++;
        if (slot == SLOTS)
            return;
        a->needs_about &= (uint8_t) ~(1 << slot);
        uint16_t i = (uint16_t)(a->chosen + slot);
        if (i >= a->count || !shelf_name(a, i, name))
            return;
        job_start(j, name, a->work.job.t.shelf[i].book, JOB_ABOUT);
        a->about = true;
        return;
    }
    if (job_run(j) == GOES_ON)
        return;
    a->about = false;
    if (j->trouble == NO_CARD || j->trouble == CARD_FULL) {
        /* Said under the chosen book, and no more light passes until the shelf is read again. */
        a->notice = j->trouble;
        a->drawn &= (uint8_t)~1;
    }
    /* The shelf may have moved while the job ran: the book is found by its name. */
    for (uint16_t i = 0; i < a->count; i++) {
        if (a->work.job.t.shelf[i].book != j->book)
            continue;
        if (j->trouble == FINE) {
            sort_key(a->work.job.t.shelf[i].key, j->info.title);
            a->shelf_dirty = true;
        }
        /* After a failure of the card nothing was saved about the book. Drawing its cover again
         * would start the light pass again, without an end. */
        if (!j->card_failed && i >= a->chosen && i < a->chosen + SLOTS)
            a->drawn &= (uint8_t) ~(1 << (i - a->chosen));
    }
}

static int64_t draw_shelf(app_t *a, gfx_surface_t *s, int64_t now)
{
    colours_t k = colours();
    if (a->scan != SCAN_DONE) {
        shelf_step(a);
        if (a->scan != SCAN_DONE)
            return now;
    }
    if (!a->count) {
        if (a->redraw) {
            shelf_scene(s, a->notice == NO_CARD     ? SHELF_NO_CARD
                           : a->notice == CARD_FULL ? SHELF_FULL
                                                    : SHELF_BARE);
            a->redraw = false;
        }
        if (a->notice != NO_CARD)
            return OS_NEVER;
        if (now >= a->turned + RETRY) {
            a->scan = SCAN_START;
            a->turned = now;
        }
        return a->turned + RETRY;
    }
    if (a->redraw) {
        gfx_clear(s, k.paper);
        a->drawn = 0;
        a->needs_about = 0;
        a->redraw = false;
    }
    about_step(a);
    /* A cover a frame, so that no frame waits for the card for long. */
    for (int slot = 0; slot < SLOTS; slot++) {
        if (!(a->drawn & 1 << slot)) {
            draw_slot(a, s, slot);
            a->drawn |= (uint8_t)(1 << slot);
            return now;
        }
    }
    return a->about || a->needs_about ? now : OS_NEVER;
}

static void draw_progress(gfx_surface_t *s, uint32_t permille)
{
    colours_t k = colours();
    gfx_rect(s, 102, 91, 126, 4, (gfx_ink_t){k.paper, 255});
    round_rect(s, 102, 91, 126, 4, 2, k.track);
    int w = (int)(126 * permille / 1000);
    if (w)
        round_rect(s, 102, 91, w, 4, 2, k.ink);
}

static int64_t draw_book(app_t *a, gfx_surface_t *s, int64_t now)
{
    colours_t k = colours();
    char line[64];
    if (a->converting) {
        if (job_run(&a->work.job) == ENDED) {
            conversion_ended(a);
            if (a->screen != BOOK)
                return now;
        } else if (!a->redraw) {
            draw_progress(s, (uint32_t)job_progress(&a->work.job));
            return now;
        }
    }
    if (!a->redraw)
        return OS_NEVER;
    a->redraw = false;
    gfx_clear(s, k.paper);
    draw_cover(a, s, a->book, &a->info, a->name, 12, 14, 76, 107, 4);
    gfx_style_t title = {os_font(OS_FONT_17_BOLD), GFX_LEFT, 0, {k.ink, 255}};
    int lines = draw_wrapped(s, 102, 27, 126, 19, 2, a->info.title, &title);
    text_cut(s, 102, 27 + 19 * (lines - 1) + 18, a->info.author, 126, OS_FONT_14, k.dim);
    if (a->converting) {
        text_cut(s, 102, 86, say(TEXT_PREPARING), 126, OS_FONT_12, k.ink);
        draw_progress(s, (uint32_t)job_progress(&a->work.job));
        return now;
    }
    uint32_t permille = a->info.pages > 1 ? a->page * 1000 / (a->info.pages - 1) : 0;
    if (a->started && a->chapter)
        text_chapter_of(os_language(), line, sizeof line, a->chapter, a->info.chapters);
    else if (a->info.chapters)
        text_chapters(os_language(), line, sizeof line, a->info.chapters);
    else
        line[0] = 0;
    int room = 126;
    if (a->started) {
        char pct[16];
        percent_text(pct, sizeof pct, permille);
        text_at(s, 228, 86, pct, OS_FONT_12, k.ink, GFX_RIGHT);
        room -= gfx_text_width(os_font(OS_FONT_12), pct, strlen(pct), 0) + 8;
        if (a->chapter && gfx_text_width(os_font(OS_FONT_12), line, strlen(line), 0) > room)
            snprintf(line, sizeof line, "%u / %u", (unsigned)a->chapter, (unsigned)a->info.chapters);
        draw_progress(s, permille);
    }
    text_cut(s, 102, 86, line, room, OS_FONT_12, k.ink);
    round_rect(s, 102, 98, 126, 24, 9, k.ink);
    text_at(s, 165, 115, say(a->started ? TEXT_READ_ON : TEXT_READ), OS_FONT_15_BOLD, k.paper,
            GFX_CENTER);
    return OS_NEVER;
}

static bool page_read(app_t *a)
{
    page_text_t *p = &a->work.page;
    char path[PATH_MAX_];
    if (!read_number(a->book, "pages", a->page, 4, &p->start) || p->start >= a->info.text_size)
        return false;
    a->offset = p->start;
    uint32_t from = p->start ? p->start - 1 : 0;
    cache_path(path, a->book, "text");
    os_file_t *f = os_open(path, OS_READ);
    size_t got = f && os_seek(f, from) ? os_read(f, p->text, sizeof p->text) : 0;
    if (f)
        os_close(f);
    if (!got)
        return false;
    p->before = p->start ? (uint8_t)p->text[0] : 0;
    p->length = (uint16_t)got;
    return true;
}

static int64_t draw_page(app_t *a, gfx_surface_t *s, int64_t now)
{
    colours_t k = colours();
    page_text_t *p = &a->work.page;
    if (a->place_dirty && now >= a->turned + SAVE_AFTER)
        place_save(a);
    int64_t next = a->place_dirty ? a->turned + SAVE_AFTER : OS_NEVER;
    if (!a->redraw)
        return next;
    a->redraw = false;
    if (!page_read(a)) {
        to_shelf(a, os_error() == OS_NO_CARD ? NO_CARD : BROKEN);
        return now;
    }
    line_t lines[LINES];
    int count;
    size_t skip = p->start ? 1 : 0;
    layout_page(p->text + skip, p->length - skip, p->before, lines, &count);
    gfx_clear(s, k.paper);
    for (int i = 0; i < count; i++) {
        const line_t *l = &lines[i];
        gfx_style_t style = {
            os_font(l->heading ? OS_FONT_15_BOLD : OS_FONT_15), GFX_LEFT, 0, {k.ink, 255}};
        gfx_text(s, 12 + l->indent, 22 + 19 * l->row, p->text + skip + l->start,
                 (size_t)(l->end - l->start), &style);
    }
    uint32_t done = a->info.pages ? (a->page + 1) * 216 / a->info.pages : 0;
    gfx_rect(s, 12, 128, 216, 2, (gfx_ink_t){k.line, 255});
    gfx_rect(s, 12, 128, (int)done, 2, (gfx_ink_t){k.ink, 255});
    return next;
}

/* Row `i` of the contents on the screen, from the file of chapters. */
static void draw_row(app_t *a, gfx_surface_t *s, os_file_t *f, int i)
{
    colours_t k = colours();
    uint8_t record[TOC_RECORD];
    char number[8];
    int y = 34 + 25 * i, n = a->top + i;
    gfx_rect(s, 0, y, GFX_W, 25, (gfx_ink_t){k.paper, 255});
    if (n >= a->info.chapters || !os_seek(f, (uint32_t)n * TOC_RECORD) ||
        os_read(f, record, sizeof record) != sizeof record)
        return;
    char *title = (char *)record + 4;
    title[ENTRY_TITLE - 1] = 0;
    bool on = n == a->chapter;
    if (on)
        round_rect(s, 4, y, 232, 24, 9, k.ink);
    /* Three digits need a wider column for the number. */
    int wide = a->info.chapters > 99 ? 8 : 0;
    snprintf(number, sizeof number, "%d", n + 1);
    text_at(s, 18 + wide / 2, y + 17, number, OS_FONT_14_BOLD, on ? k.paper : k.dim, GFX_CENTER);
    text_cut(s, 34 + wide, y + 17, title, 190 - wide, on ? OS_FONT_15_BOLD : OS_FONT_15,
             on ? k.paper : k.ink);
}

static int64_t draw_contents(app_t *a, gfx_surface_t *s, int64_t now)
{
    colours_t k = colours();
    char line[48];
    bool scrolled = a->top != a->shown_top;
    if (!a->redraw && !scrolled && a->chapter == a->shown)
        return OS_NEVER;
    if (a->redraw || scrolled) {
        gfx_clear(s, k.paper);
        text_at(s, 12, 25, say(TEXT_CONTENTS), OS_FONT_19_BOLD, k.ink, GFX_LEFT);
        if (!a->info.chapters) {
            contents_scene(s);
            a->redraw = false;
            return OS_NEVER;
        }
        text_chapters(os_language(), line, sizeof line, a->info.chapters);
        text_at(s, 228, 25, line, OS_FONT_12, k.dim, GFX_RIGHT);
    }
    os_file_t *f = open_cache(a->book, "toc");
    if (!f) {
        to_shelf(a, card_trouble());
        return now;
    }
    for (int i = 0; i < ROWS; i++) {
        int n = a->top + i;
        if (a->redraw || scrolled || n == a->chapter || n == a->shown)
            draw_row(a, s, f, i);
    }
    os_close(f);
    a->redraw = false;
    a->shown = a->chapter;
    a->shown_top = a->top;
    return OS_NEVER;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    app_t *a = app;
    switch (a->screen) {
    case SHELF:
        return draw_shelf(a, s, now);
    case BOOK:
        return draw_book(a, s, now);
    case PAGE:
        return draw_page(a, s, now);
    default:
        return draw_contents(a, s, now);
    }
}

const os_app_t app_reader = {SUMIOS_API, sizeof(app_t), open, close, key, draw};
