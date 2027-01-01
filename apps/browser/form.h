/* Forms: how a page keeps them, what the reader typed, and what is sent.
 *
 * A control is a record among the link addresses of a page, so the keys that find links find it
 * too. An address starts with "https://", a record with a capital letter. Nothing that the reader
 * typed is ever in there: it stays in memory, and passwords only until they are sent.
 *
 * A page can be laid out again in another look, and then its records are in other places. Each
 * control has a number that stays the same, and what was typed belongs to the number. */
#pragma once
/* Small rather than fast: this runs for a tag or a key. The loops over every byte are in scan.c. */
#pragma GCC push_options
#pragma GCC optimize("Os")
#include "cookie.h"

/* The letter, its marks, the link of its form and its own number in three digits each. Then texts,
 * parted by US. */
enum { RECORD_HEAD = 8, DIGITS = 3, US = 0x1f, FIELDS = 96, TYPED = 1024, OPTIONS = 256 };
enum {
    FORM = 'F', /* action */
    FORM_END = 'E',
    SECRET = 'P', /* name, hint. The value of a page is left out. */
    LINE = 'T',   /* name, hint, value */
    AREA = 'A',   /* the same */
    CHECK = 'C',  /* name, value */
    RADIO = 'R',  /* the same */
    SILENT = 'H', /* the same */
    SELECT = 'S', /* name */
    OPTION = 'O', /* value, label. Without NAMED the label is the value. */
    BUTTON = 'B', /* action, name, value */
};
enum { TICKED = 1, POSTS = 2, MANY = 4, NAMED = 4, IMAGE = 4, OFF = 8 };
/* Why a form cannot be sent, in the marks of its FORM above POSTS. */
enum { FORM_GOOD, FORM_OTHER, FORM_FILES, FORM_LONG, FORM_SECRET, FORM_LOST };

/* What a row starts a control with. Such bytes cannot come from a page. A button ends with IS_ROOM,
 * and the others go on with their number. */
enum {
    HAS_TEXT = 1,
    HAS_HINT,
    HAS_LIST,
    IS_OFF,
    IS_ON,
    IS_RADIO,
    IS_CHOSEN,
    IS_BUTTON = 11,
    IS_ROOM,
};

static void put_number(char *out, uint16_t v)
{
    out[0] = (char)(64 | v >> 12);
    out[1] = (char)(64 | (v >> 6 & 63));
    out[2] = (char)(64 | (v & 63));
}

static uint16_t number_at(const char *s)
{
    return (uint16_t)((s[0] & 63) << 12 | (s[1] & 63) << 6 | (s[2] & 63));
}

static uint16_t record_form(const char *r)
{
    return number_at(r + 2);
}

static uint16_t record_number(const char *r)
{
    return number_at(r + 2 + DIGITS);
}

static bool is_record(const char *s)
{
    return *s >= 'A' && *s <= 'Z' && strlen(s) >= RECORD_HEAD;
}

static void record_head(char *r, char kind, int marks, uint16_t form, uint16_t number)
{
    r[0] = kind;
    r[1] = (char)(64 | marks);
    put_number(r + 2, form);
    put_number(r + 2 + DIGITS, number);
}

/* Text `i` of a record. Empty when there is none. */
static part_t record_text(const char *r, int i)
{
    const char *p = r + RECORD_HEAD, *end = p + strlen(p);
    for (; i && p < end; i--) {
        p = scan_byte(p, end, US);
        p += p < end;
    }
    return (part_t){p, (size_t)(scan_byte(p, end, US) - p)};
}

/* ---- What the reader typed or chose ---- */

/* For each control its letter, its number in two bytes and the text with a zero. A box or a choice
 * has "1" or nothing, a list the words that it shows. All of it belongs to one page. */
typedef struct {
    char text[TYPED];
    uint16_t used;
    uint8_t page;
} typed_t;

static char *typed_at(typed_t *t, uint16_t number)
{
    for (char *p = t->text; p < t->text + t->used; p += 4 + strlen(p + 3))
        if ((unsigned char)p[1] == number >> 8 && (unsigned char)p[2] == (number & 255))
            return p;
    return NULL;
}

static const char *typed_text(typed_t *t, uint16_t number)
{
    const char *p = typed_at(t, number);
    return p ? p + 3 : NULL;
}

static void typed_cut(typed_t *t, char *p)
{
    size_t n = 4 + strlen(p + 3);
    memmove(p, p + n, t->used - (size_t)(p - t->text) - n);
    t->used -= n;
    erase(t->text + t->used, n);
}

/* NULL takes it back. False when there is no room, and then the old text stays. */
static bool typed_set(typed_t *t, char kind, uint16_t number, const char *text)
{
    char *old = typed_at(t, number);
    size_t n = text ? 4 + strlen(text) : 0;
    if (t->used - (old ? 4 + strlen(old + 3) : 0) + n > TYPED)
        return false;
    if (old)
        typed_cut(t, old);
    if (text) {
        char *p = t->text + t->used;
        p[0] = kind;
        p[1] = (char)(number >> 8);
        p[2] = (char)number;
        memcpy(p + 3, text, n - 3);
        t->used += n;
    }
    return true;
}

static void typed_secrets(typed_t *t)
{
    for (char *p = t->text; p < t->text + t->used;)
        if (*p == SECRET)
            typed_cut(t, p);
        else
            p += 4 + strlen(p + 3);
}

static void typed_page(typed_t *t, uint8_t page)
{
    if (t->page != page)
        erase(t, sizeof *t);
    t->page = page;
}

/* ---- What is sent ---- */

typedef struct {
    char *at, *limit; /* NULL when something did not fit. */
    bool more;
} form_writer_t;

static void write_raw(form_writer_t *w, const char *s, size_t n)
{
    if (!w->at || (size_t)(w->limit - w->at) < n)
        w->at = NULL;
    else {
        memcpy(w->at, s, n);
        w->at += n;
    }
}

/* A new line is CR LF in every form. */
static void write_text(form_writer_t *w, part_t s)
{
    const char *p = s.p, *end = s.p + s.n;
    while (w->at) {
        const char *stop = scan_byte(p, end, '\n');
        w->at = url_encode(w->at, w->limit, p, stop);
        if (stop == end)
            return;
        write_raw(w, "%0D%0A", 6);
        p = stop + 1;
    }
}

static void write_pair(form_writer_t *w, part_t name, const char *ending, part_t value)
{
    write_raw(w, "&", w->more);
    w->more = true;
    write_text(w, name);
    write_raw(w, ending, strlen(ending));
    write_raw(w, "=", 1);
    write_text(w, value);
}

/* Goes over the records of one form on the card with a window of memory. */
enum { RECORD_ROOM = 2048, RECORD_MOST = 1100 };
typedef struct {
    os_file_t *file;
    char *window; /* RECORD_ROOM + 1 bytes */
    size_t at, have;
    uint32_t link; /* of the record at `at` */
} records_t;

static bool records_from(records_t *r, os_file_t *file, uint32_t links, uint16_t link, char *window)
{
    *r = (records_t){.file = file, .window = window, .link = link};
    if (!link || !os_seek(file, links + link - 1))
        return false;
    r->have = os_read(file, window, RECORD_ROOM);
    window[r->have] = 0;
    return true;
}

/* The record there, and go on behind it. NULL at the end of the page or when the card is wrong. */
static const char *records_next(records_t *r, uint16_t *link)
{
    if (r->have - r->at < RECORD_MOST && r->have == RECORD_ROOM) {
        memmove(r->window, r->window + r->at, r->have - r->at);
        r->have -= r->at;
        r->at = 0;
        r->have += os_read(r->file, r->window + r->have, RECORD_ROOM - r->have);
        r->window[r->have] = 0;
    }
    const char *s = r->window + r->at;
    size_t n = strlen(s) + 1;
    if (r->at + n > r->have)
        return NULL;
    *link = (uint16_t)r->link;
    r->at += n;
    r->link += n;
    return s;
}

/* Write what the form `form` sends when its button `button` is pressed. Returns FORM_GOOD or why it
 * cannot be. With `post` false the text goes into an address, which ends up in the history, among
 * the bookmarks and in the logs of the server. So a form with a password is never sent that way.
 *
 * `again` is for a form that was sent before. Its passwords are gone. */
static int form_write(records_t *r, typed_t *typed, uint16_t form, uint16_t button, bool post,
                      bool again, form_writer_t *w)
{
    char name[256] = "";
    uint16_t link = 0;
    const char *s = records_next(r, &link);
    if (!s || *s != FORM || link != form)
        return FORM_LOST;
    int why = s[1] >> 2 & 7;
    if (why)
        return why;
    while ((s = records_next(r, &link))) {
        if (*s < 'A' || *s > 'Z')
            continue; /* A link. */
        if (strlen(s) < RECORD_HEAD || record_form(s) != form)
            return FORM_LOST;
        if (*s == FORM_END)
            return w->at ? FORM_GOOD : FORM_LONG;
        const char *mine = typed_text(typed, record_number(s));
        part_t first = record_text(s, 0), own = {mine, mine ? strlen(mine) : 0};
        bool on = mine ? *mine : s[1] & TICKED;
        switch (*s) {
        case SILENT:
            write_pair(w, first, "", record_text(s, 1));
            break;
        case SECRET:
            if (!post)
                return FORM_SECRET;
            if (again && !mine)
                return FORM_LOST;
            write_pair(w, first, "", own);
            break;
        case LINE:
        case AREA:
            write_pair(w, first, "", mine ? own : record_text(s, 2));
            break;
        case CHECK:
        case RADIO:
            if (on)
                write_pair(w, first, "", record_text(s, 1));
            break;
        case SELECT:
            if (first.n >= sizeof name)
                return FORM_LONG;
            memcpy(name, first.p, first.n);
            name[first.n] = 0;
            break;
        case OPTION:
            if (on && !(s[1] & OFF))
                write_pair(w, (part_t){name, strlen(name)}, "", first);
            break;
        case BUTTON:
            first = record_text(s, 1);
            if (link != button)
                break;
            if (s[1] & IMAGE) {
                /* The place that was clicked in the picture. */
                write_pair(w, first, first.n ? ".x" : "x", (part_t){"0", 1});
                write_pair(w, first, first.n ? ".y" : "y", (part_t){"0", 1});
            } else if (first.n)
                write_pair(w, first, "", record_text(s, 2));
            break;
        default:
            return FORM_LOST;
        }
    }
    return FORM_LOST;
}
#pragma GCC pop_options
