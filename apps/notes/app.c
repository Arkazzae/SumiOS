/* Notes. Each note is a plain text file in /notes on the card, and its name is the title. A line
 * that starts with "- [ ] " or "- [x] " is an item with a box.
 *
 * The editor keeps the title and the text in one gap buffer: the title is its first line. Rows are
 * wrapped from the first row on the screen down, so a key never wraps the whole note. */
#include <stdio.h>
#include <string.h>

#include "sumios.h"
#include "../common/russian.h"
#include "scene.h"
#include "text.h"

static const text_t months[] = {
    TEXT_MONTH_1, TEXT_MONTH_2, TEXT_MONTH_3, TEXT_MONTH_4,  TEXT_MONTH_5,  TEXT_MONTH_6,
    TEXT_MONTH_7, TEXT_MONTH_8, TEXT_MONTH_9, TEXT_MONTH_10, TEXT_MONTH_11, TEXT_MONTH_12,
};

static const text_t weekdays[] = {
    TEXT_WEEKDAY_1, TEXT_WEEKDAY_2, TEXT_WEEKDAY_3, TEXT_WEEKDAY_4,
    TEXT_WEEKDAY_5, TEXT_WEEKDAY_6, TEXT_WEEKDAY_7,
};

static const char *say(text_t id)
{
    return text_in(os_language(), id);
}

enum {
    TEXT_MAX = 32 * 1024,    /* The longest note that can be edited. */
    BUFFER = TEXT_MAX + 256, /* The title goes in front of the text. */
    TITLE_MAX = 240,         /* Bytes of a file name before " 99.txt". */
    PATH = 272,
    ROWS = 8, /* Rows on the screen, the last one cut off. */
    ROW_BYTES = 200,
    POOL = 28 * 1024, /* Names and dates of the list. */
    NOTES_MAX = 1024,
    PREVIEW = 100, /* A row of Cyrillic takes two bytes a letter. */
    CHUNK = 4096, /* Bytes read or written per frame. */
    SCAN = 32,    /* Folder entries read per frame. */
    SAVE_AFTER = 2000000,
    RETRY = 2000000,
    NOTICE = 2500000,
    STEADY = 1000000,     /* The cursor blinks only when no key came for this long, */
    BLINK = 530000,       /* in this rhythm, */
    BLINK_FOR = 10000000, /* and then it stays. */
    STRIP = 114,          /* Top of the line that says what went wrong. */
    PLACE_VERSION = 1,
};

enum { LIST, EDIT };
enum { TITLE, PLAIN, ITEM, DONE };
enum { SCANNING, READY, UNREADABLE };
enum { QUIET, NOTE_FULL, NOT_DELETED };

static const char item_open[] = "- [ ] ";

typedef struct {
    uint16_t start, text, end; /* The row shows text .. end. Before `text` is the box of an item. */
    uint16_t line;             /* Where the line that the row belongs to starts. */
    uint8_t kind;
    int16_t baseline;
} row_t;

typedef struct {
    int16_t baseline;
    uint8_t kind, marks, length; /* Marks: a box, the date. */
    char bytes[ROW_BYTES];
} shown_t;

typedef struct {
    char text[BUFFER];
    uint16_t gap, after; /* The gap is text[gap .. after]. The cursor is at the gap. */
    uint16_t title_end;  /* Where the first line ends. */
    uint16_t top, top_line;
    int16_t want_x; /* Up and down keep this column, -1 when it follows the cursor. */
    uint16_t done;  /* Bytes read or written so far. */
    uint32_t original, checksum; /* Last complete file, and the one being checked or written. */
    bool checking;
    os_file_t *file;
    shown_t shown[ROWS];
    int8_t shown_rows, shown_cursor_row;
    int16_t shown_cursor_x;
} editor_t;

typedef struct {
    uint16_t order[NOTES_MAX]; /* Offsets in the pool, newest first. */
    uint8_t pool[POOL];        /* Per note four bytes of date, then the name and a zero. */
    uint16_t count, used, hidden;
    int16_t selected, first;
    uint8_t state;
    os_error_t error;
    bool confirm, yes; /* The question, and Delete chosen in it. */
    os_folder_t *folder;
    char stray[OS_NAME_MAX + 1]; /* A note whose saving was cut short. */
    char preview[3][PREVIEW];
    int32_t preview_of[3];
    uint32_t shown[4]; /* What the heading and the three rows showed. */
} list_t;

typedef struct {
    uint8_t screen;
    char name[OS_NAME_MAX + 1]; /* File of the open note, empty while it is new. */
    uint32_t changed;
    int32_t cursor; /* Where it goes once the note is read, -1 for the start of the text. */
    bool dirty, loading, read_only, full, cut_short;
    os_error_t problem; /* Why the last save failed. */
    uint8_t notice, shown_strip, repairs;
    int64_t edited, retry_at, key_at, notice_until;
    int16_t title_width;
    char date[32];
    uint8_t ascii[2][95]; /* Widths of the printable ASCII characters, title and text. */
    union {
        list_t list;
        editor_t edit;
    };
} notes_t;

typedef struct {
    uint8_t version, screen;
    uint16_t cursor;
    char name[OS_NAME_MAX + 1];
} place_t;

static gfx_ink_t ink(uint32_t rgb)
{
    return (gfx_ink_t){gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb), 255};
}

static const uint32_t yellow = 0xFFD60A, black = 0x000000, dim = 0x4C4003, done_ink = 0x6B5A04,
                      pale = 0xBFA008;

static void text(gfx_surface_t *s, int x, int y, const char *line, os_font_t font,
                 gfx_align_t align, uint32_t colour)
{
    gfx_style_t style = {os_font(font), align, 0, ink(colour)};
    gfx_text_ellipsis(s, x, y, line, strlen(line), GFX_W - 24, &style);
}

/* --- Dates --- */

static int month_days(int year, int month)
{
    static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (year % 4 == 0 && year % 100) || year % 400 == 0;
    return days[month - 1] + (month == 2 && leap);
}

/* Seconds since 1970 on the clock of the device, as files are dated. 0 when it is not known. */
static uint32_t clock_seconds(void)
{
    os_time_t t;
    if (!os_time(&t) || t.year < 1970)
        return 0;
    uint32_t days = t.day - 1u;
    for (int y = 1970; y < t.year; y++)
        days += 337u + (unsigned)month_days(y, 2);
    for (int m = 1; m < t.month; m++)
        days += (unsigned)month_days(t.year, m);
    return days * 86400 + t.hour * 3600u + t.minute * 60u + t.second;
}

static int this_year(void)
{
    os_time_t t;
    return os_time(&t) ? t.year : 0;
}

/* "12 Dec", from seconds since 1970, and the year unless it is `this_year`. */
static void day_month(uint32_t seconds, char *out, size_t size, int this_year)
{
    uint32_t days = seconds / 86400;
    int y = 1970, m = 1;
    while (days >= 337u + (unsigned)month_days(y, 2))
        days -= 337u + (unsigned)month_days(y++, 2);
    while (days >= (unsigned)month_days(y, m))
        days -= (unsigned)month_days(y, m++);
    const char *month = say(months[m - 1]);
    if (y != this_year)
        text_date_year(os_language(), out, size, days + 1, month, y);
    else
        text_date(os_language(), out, size, days + 1, month);
}

/* Today, Yesterday, a weekday, "12 Dec", and with the year when it is older. */
static void when(uint32_t changed, char *out, size_t size)
{
    uint32_t now = clock_seconds(), day = changed / 86400, today = now / 86400;
    *out = 0;
    if (!changed)
        return;
    if (now && day == today)
        snprintf(out, size, "%s", say(TEXT_TODAY));
    else if (now && day + 1 == today)
        snprintf(out, size, "%s", say(TEXT_YESTERDAY));
    else if (now && day < today && day + 7 > today)
        snprintf(out, size, "%s", say(weekdays[(day + 3) % 7]));
    else
        day_month(changed, out, size, this_year());
}

/* --- Names and paths --- */

static bool ends_with(const char *name, const char *ending)
{
    size_t n = strlen(name), e = strlen(ending);
    if (n <= e)
        return false;
    for (size_t i = 0; i < e; i++)
        if ((name[n - e + i] | 32) != ending[i])
            return false;
    return true;
}

/* "/notes/" and the name, with another ending of four bytes unless `ending` is NULL. */
static void note_path(char out[PATH], const char *name, const char *ending)
{
    size_t n = strlen(name);
    memcpy(out, "/notes/", 7);
    memcpy(out + 7, name, n + 1);
    if (ending)
        memcpy(out + 7 + n - 4, ending, 5);
}

static bool same_ignoring_case(const char *a, const char *b)
{
    for (; *a && (*a | 32) == (*b | 32); a++, b++)
        ;
    return *a == *b;
}

/* A file name from a line of text: characters the card cannot store become a dash, spaces and
 * dots at the ends go, and it is cut to TITLE_MAX bytes. */
static size_t clean_name(const char *line, size_t size, char out[TITLE_MAX + 1])
{
    const char *p = line, *end = line + size;
    size_t n = 0;
    while (p < end) {
        const char *from = p;
        uint32_t c = gfx_utf8(&p, end);
        size_t length = (size_t)(p - from);
        bool bad = c < 32 || c == 127 || c == 0xFFFD || (c < 128 && strchr("\\/:*?\"<>|", (int)c));
        if (n + (bad ? 1 : length) > TITLE_MAX)
            break;
        if (bad)
            out[n++] = '-';
        else if (n || (c != ' ' && c != '.'))
            for (size_t i = 0; i < length; i++)
                out[n++] = from[i];
    }
    while (n && (out[n - 1] == ' ' || out[n - 1] == '.'))
        n--;
    out[n] = 0;
    return n;
}

/* --- The gap buffer --- */

static uint16_t length(const editor_t *e)
{
    return (uint16_t)(BUFFER - (e->after - e->gap));
}

static char at(const editor_t *e, uint16_t i)
{
    return e->text[i < e->gap ? i : i + e->after - e->gap];
}

static void move_gap(editor_t *e, uint16_t to)
{
    if (to < e->gap) {
        uint16_t n = e->gap - to;
        memmove(e->text + e->after - n, e->text + to, n);
        e->after -= n;
    } else {
        uint16_t n = to - e->gap;
        memmove(e->text + e->gap, e->text + e->after, n);
        e->after += n;
    }
    e->gap = to;
}

static void erase(editor_t *e, uint16_t from, uint16_t to)
{
    move_gap(e, from);
    e->after += to - from;
}

static uint16_t line_start(const editor_t *e, uint16_t p)
{
    while (p > 0 && at(e, p - 1) != '\n')
        p--;
    return p;
}

/* 0 for a line that is not an item, 1 for an open one, 2 for a ticked one. */
static int item_at(const editor_t *e, uint16_t line)
{
    if (!line || line + 6 > length(e))
        return 0;
    for (int i = 0; i < 6; i++)
        if (i != 3 && at(e, (uint16_t)(line + i)) != item_open[i])
            return 0;
    char box = at(e, line + 3);
    return box == ' ' ? 1 : (box | 32) == 'x' ? 2 : 0;
}

/* True when `p` is where the text of an item begins, right after its box. */
static bool after_box(const editor_t *e, uint16_t p)
{
    return p >= 7 && at(e, p - 7) == '\n' && item_at(e, p - 6);
}

/* Copies the character at `p` and returns how many bytes it has, as gfx_utf8 reads it. */
static uint16_t character(const editor_t *e, uint16_t p, char out[4])
{
    uint16_t n = 0, end = length(e);
    while (n < 4 && p + n < end) {
        out[n] = at(e, p + n);
        n++;
    }
    const char *q = out;
    gfx_utf8(&q, out + n);
    return (uint16_t)(q - out);
}

static uint16_t before(const editor_t *e, uint16_t p)
{
    char c[4];
    uint16_t q = p - 1;
    for (int i = 0; i < 3 && q > 0 && (at(e, q) & 0xC0) == 0x80; i++)
        q--;
    return q + character(e, q, c) == p ? q : p - 1;
}

/* --- Rows --- */

static const gfx_font_t *font_of(int kind)
{
    return os_font(kind == TITLE ? OS_FONT_19_BOLD : OS_FONT_15);
}

static int left_of(int kind)
{
    return kind == ITEM || kind == DONE ? 33 : 12;
}

static int advance(const notes_t *n, int kind, uint16_t p, uint16_t *next)
{
    char c[4];
    unsigned b = (uint8_t)at(&n->edit, p);
    if (b >= 32 && b < 127) {
        *next = p + 1;
        return n->ascii[kind != TITLE][b - 32];
    }
    uint16_t size = character(&n->edit, p, c);
    *next = p + size;
    return gfx_text_width(font_of(kind), c, size, 0);
}

static int span_width(const notes_t *n, int kind, uint16_t from, uint16_t to)
{
    int w = 0;
    for (uint16_t p = from; p < to;)
        w += advance(n, kind, p, &p);
    return w;
}

/* Where a row that starts at `from` ends: after the last space that fits, else after the last
 * character that fits. Spaces may run past the edge. */
static uint16_t wrap(const notes_t *n, uint16_t from, int kind, int width)
{
    const editor_t *e = &n->edit;
    int x = 0;
    uint16_t p = from, end = length(e), space = 0;
    while (p < end && at(e, p) != '\n') {
        uint16_t next;
        int w = advance(n, kind, p, &next);
        if (next - from > ROW_BYTES)
            return space ? space : p;
        if (at(e, p) != ' ' && x + w > width)
            return space ? space : p > from ? p : next;
        x += w;
        p = next;
        if (at(e, p - 1) == ' ')
            space = p;
    }
    return p;
}

static void row_at(const notes_t *n, uint16_t start, uint16_t line, row_t *r)
{
    int item = item_at(&n->edit, line);
    r->start = start;
    r->line = line;
    r->kind = !line ? TITLE : item == 2 ? DONE : item ? ITEM : PLAIN;
    r->text = item && start == line ? start + 6 : start;
    r->end = wrap(n, r->text, r->kind, start ? GFX_W - 12 - left_of(r->kind) : n->title_width);
}

static bool last_row(const editor_t *e, const row_t *r)
{
    return r->end == length(e);
}

static uint16_t next_start(const editor_t *e, const row_t *r)
{
    return r->end + (!last_row(e, r) && at(e, r->end) == '\n');
}

static uint16_t next_line(const editor_t *e, const row_t *r)
{
    return !last_row(e, r) && at(e, r->end) == '\n' ? r->end + 1 : r->line;
}

static void row_before(const notes_t *n, const row_t *r, row_t *out)
{
    uint16_t line = r->start > r->line ? r->line : line_start(&n->edit, r->line - 1);
    row_at(n, line, line, out);
    while (next_start(&n->edit, out) < r->start)
        row_at(n, next_start(&n->edit, out), line, out);
}

static bool holds(const editor_t *e, const row_t *r, uint16_t p)
{
    return p >= r->start &&
           (p < r->end || (p == r->end && (last_row(e, r) || at(e, r->end) == '\n')));
}

/* Which line says what went wrong, 0 for none. */
static int strip_id(const notes_t *n)
{
    if (n->problem)
        return n->problem == OS_NO_CARD ? 1 : n->problem == OS_FULL ? 2 : 3;
    if (n->notice)
        return 3 + n->notice;
    return n->cut_short ? 6 : n->read_only ? 7 : 0;
}

static int limit(const notes_t *n)
{
    return strip_id(n) ? STRIP : GFX_H;
}

static int band_top(const row_t *rows, int i)
{
    return i == 0 ? 0 : rows[i].baseline - (rows[i].kind == TITLE ? 20 : 17);
}

/* The rows on the screen, from the top down. */
static int layout(const notes_t *n, row_t rows[ROWS])
{
    const editor_t *e = &n->edit;
    uint16_t start = e->top, line = e->top_line;
    int count = 0, baseline = 0;
    while (count < ROWS) {
        row_t *r = &rows[count];
        row_at(n, start, line, r);
        if (!count)
            baseline = r->kind == TITLE ? 30 : 25;
        else
            baseline += r->kind == TITLE ? 25 : rows[count - 1].kind == TITLE ? 27 : 22;
        r->baseline = (int16_t)baseline;
        if (band_top(rows, count) >= limit(n) || (limit(n) < GFX_H && baseline + 5 > limit(n)))
            break;
        count++;
        if (last_row(e, r))
            break;
        start = next_start(e, r);
        line = next_line(e, r);
    }
    return count;
}

static int find_cursor(const editor_t *e, const row_t *rows, int count)
{
    for (int i = 0; i < count; i++)
        if (holds(e, &rows[i], e->gap))
            return i;
    return -1;
}

static void top_at_cursor(notes_t *n)
{
    editor_t *e = &n->edit;
    row_t r;
    uint16_t line = line_start(e, e->gap);
    row_at(n, line, line, &r);
    while (!holds(e, &r, e->gap))
        row_at(n, next_start(e, &r), line, &r);
    e->top = r.start;
    e->top_line = line;
}

/* Scrolls so that the cursor is on the screen. One row stays above it, so that an edit never
 * moves the first row; only at the start of a line can the cursor be on the first row. */
static void settle(notes_t *n)
{
    editor_t *e = &n->edit;
    row_t rows[ROWS];
    if (e->gap < e->top)
        top_at_cursor(n);
    for (int i = 0; i < ROWS; i++) {
        int count = layout(n, rows), k = find_cursor(e, rows, count);
        if (k < 0) {
            top_at_cursor(n);
        } else if (k == 0 && e->top != e->top_line) {
            row_t above;
            row_before(n, &rows[0], &above);
            e->top = above.start;
            e->top_line = above.line;
        } else if (rows[k].baseline + 5 > limit(n) && k > 0) {
            e->top = next_start(e, &rows[0]);
            e->top_line = next_line(e, &rows[0]);
        } else {
            return;
        }
    }
}

static int cursor_x(const notes_t *n, const row_t *r)
{
    int x = left_of(r->kind) + span_width(n, r->kind, r->text, n->edit.gap);
    return x < GFX_W - 4 ? x : GFX_W - 4;
}

/* The place in a row nearest to column `x`. */
static uint16_t column(const notes_t *n, const row_t *r, int x)
{
    const editor_t *e = &n->edit;
    uint16_t p = r->text, stop = r->end;
    if (!last_row(e, r) && at(e, r->end) != '\n' && stop > p)
        stop = before(e, stop);
    for (int at_x = left_of(r->kind); p < stop;) {
        uint16_t next;
        int w = advance(n, r->kind, p, &next);
        if (at_x + w / 2 >= x)
            break;
        at_x += w;
        p = next;
    }
    return p;
}

/* --- Editing --- */

static void find_title(editor_t *e)
{
    const char *line = memchr(e->text, '\n', e->gap);
    if (line) {
        e->title_end = (uint16_t)(line - e->text);
        return;
    }
    line = memchr(e->text + e->after, '\n', BUFFER - e->after);
    e->title_end = line ? (uint16_t)(line - e->text - (e->after - e->gap)) : length(e);
}

/* Keeps the cursor out of the box of an item. */
static void fix_cursor(editor_t *e)
{
    uint16_t line = e->gap;
    for (int i = 0; i < 6 && line > 0 && at(e, line - 1) != '\n'; i++)
        line--;
    if (line > 0 && at(e, line - 1) == '\n' && item_at(e, line) && e->gap < line + 6)
        move_gap(e, line + 6);
}

static void changed(notes_t *n, int64_t now)
{
    editor_t *e = &n->edit;
    find_title(e);
    n->dirty = true;
    n->edited = now;
    n->changed = clock_seconds();
    if (e->file) {
        os_close(e->file);
        e->file = NULL;
        e->checking = false;
    }
}

static bool insert(notes_t *n, const char *bytes, uint16_t size)
{
    editor_t *e = &n->edit;
    uint16_t total = length(e) + size, title = e->title_end;
    if (e->gap <= title)
        title = *bytes == '\n' ? e->gap : title + size;
    if (total > BUFFER || total > title + 1 + TEXT_MAX ||
        (title > TITLE_MAX && title > e->title_end)) {
        n->notice = NOTE_FULL;
        return false;
    }
    memcpy(e->text + e->gap, bytes, size);
    e->gap += size;
    return true;
}

static bool enter(notes_t *n)
{
    editor_t *e = &n->edit;
    uint16_t line = line_start(e, e->gap);
    if (!item_at(e, line))
        return insert(n, "\n", 1);
    if (e->gap > line + 6 || (e->gap < length(e) && at(e, e->gap) != '\n'))
        return insert(n, "\n- [ ] ", 7);
    erase(e, line, line + 6);
    return true;
}

/* A line becomes an item, then Tab ticks and unticks it. */
static bool tab(notes_t *n)
{
    editor_t *e = &n->edit;
    uint16_t cursor = e->gap, line = line_start(e, cursor);
    int item = item_at(e, line);
    if (!line)
        return false;
    if (item) {
        move_gap(e, line + 3);
        e->text[e->after] = item == 1 ? 'x' : ' ';
        move_gap(e, cursor);
        return true;
    }
    move_gap(e, line);
    if (!insert(n, item_open, 6))
        return false;
    move_gap(e, cursor + 6);
    return true;
}

static bool backspace(editor_t *e)
{
    uint16_t p = e->gap;
    /* The title is a file name. Joining a paragraph to it would lose the text on save. */
    if (!p || p == e->title_end + 1)
        return false;
    erase(e, after_box(e, p) ? p - 6 : before(e, p), p);
    return true;
}

static bool delete_next(editor_t *e)
{
    char c[4];
    uint16_t p = e->gap;
    if (p == length(e) || p == e->title_end)
        return false;
    erase(e, p, at(e, p) == '\n' && item_at(e, p + 1) ? p + 7 : p + character(e, p, c));
    return true;
}

static void left(editor_t *e)
{
    if (e->gap)
        move_gap(e, after_box(e, e->gap) ? e->gap - 7 : before(e, e->gap));
}

static void right(editor_t *e)
{
    char c[4];
    uint16_t p = e->gap;
    if (p == length(e))
        return;
    move_gap(e, at(e, p) == '\n' ? p + 1 + (item_at(e, p + 1) ? 6 : 0) : p + character(e, p, c));
}

static void up_down(notes_t *n, int way)
{
    editor_t *e = &n->edit;
    row_t rows[ROWS], target;
    int count = layout(n, rows), k = find_cursor(e, rows, count);
    if (k < 0)
        return;
    if (e->want_x < 0)
        e->want_x = (int16_t)cursor_x(n, &rows[k]);
    if (way > 0 && last_row(e, &rows[k])) {
        move_gap(e, length(e));
        return;
    }
    if (way < 0 && rows[k].start == 0) {
        move_gap(e, 0);
        return;
    }
    if (way > 0)
        row_at(n, next_start(e, &rows[k]), next_line(e, &rows[k]), &target);
    else if (k > 0)
        target = rows[k - 1];
    else
        row_before(n, &rows[k], &target);
    move_gap(e, column(n, &target, e->want_x));
}

/* --- Reading and saving --- */

/* A different card can have a note with the same name, length and date. */
static uint32_t add_byte(uint32_t sum, char byte)
{
    return (sum ^ (uint8_t)byte) * 16777619u;
}

#define EMPTY_NOTE 2166136261u

static void open_note(notes_t *n, const char *name)
{
    editor_t *e = &n->edit;
    char path[PATH];
    os_entry_t entry = {0};
    memset(e, 0, sizeof *e);
    e->after = BUFFER;
    e->original = EMPTY_NOTE;
    e->want_x = -1;
    e->shown_cursor_row = -1;
    snprintf(n->name, sizeof n->name, "%s", name);
    note_path(path, n->name, NULL);
    n->read_only = os_look(path, &entry) && entry.size > TEXT_MAX;
    n->changed = entry.changed;
    n->title_width = 0;
    n->cut_short = n->dirty = false;
    n->problem = OS_OK;
    e->file = os_open(path, OS_READ);
    n->loading = e->file;
    if (!e->file) {
        n->cut_short = n->read_only = true;
        return;
    }
    e->gap = (uint16_t)strlen(name) - 4;
    memcpy(e->text, name, e->gap);
    e->text[e->gap++] = '\n';
}

/* Reads the next part of the note. Windows line endings become plain ones. */
static void load_step(notes_t *n)
{
    editor_t *e = &n->edit;
    uint16_t room = TEXT_MAX - e->done, want = room < CHUNK ? room : CHUNK;
    size_t got = os_read(e->file, e->text + e->gap, want);
    for (size_t i = 0; i < got; i++)
        e->original = add_byte(e->original, e->text[e->gap + i]);
    e->gap += (uint16_t)got;
    e->done += (uint16_t)got;
    if (got == want && e->done < TEXT_MAX)
        return;
    n->cut_short = got < want && os_error() != OS_OK;
    n->read_only |= n->cut_short;
    os_close(e->file);
    e->file = NULL;
    n->loading = false;
    uint16_t to = 0;
    for (uint16_t i = 0; i < e->gap; i++)
        if (e->text[i] != '\r' || i + 1 == e->gap || e->text[i + 1] != '\n')
            e->text[to++] = e->text[i];
    e->gap = to;
    find_title(e);
    int32_t cursor = n->cursor >= 0 ? n->cursor : e->title_end + 1;
    move_gap(e, (uint16_t)(cursor < length(e) ? cursor : length(e)));
    while (e->gap < length(e) && (e->text[e->after] & 0xC0) == 0x80)
        move_gap(e, e->gap + 1);
    fix_cursor(e);
    n->full = true;
}

static void stop_saving(notes_t *n, int64_t now)
{
    editor_t *e = &n->edit;
    char path[PATH];
    n->problem = os_error() == OS_OK ? OS_FAILED : os_error();
    n->retry_at = now + RETRY;
    if (!e->file)
        return;
    os_close(e->file);
    e->file = NULL;
    if (e->checking) {
        e->checking = false;
        return;
    }
    if (n->problem != OS_NO_CARD) {
        note_path(path, n->name, ".new");
        os_remove(path);
    }
}

/* The name a note gets from its first line, or from the first line with text in it. */
static bool wanted_name(const editor_t *e, char out[TITLE_MAX + 1])
{
    char line[TITLE_MAX + 1];
    for (uint16_t p = 0, end = length(e); p < end; p++) {
        uint16_t n = 0;
        for (; p < end && at(e, p) != '\n'; p++)
            if (n < TITLE_MAX)
                line[n++] = at(e, p);
        if (clean_name(line, n, out))
            return true;
    }
    return false;
}

/* A free file name for `wanted`, with a number when it is taken. */
static bool free_name(const notes_t *n, const char *wanted, char out[OS_NAME_MAX + 1])
{
    char path[PATH];
    os_entry_t entry;
    for (int number = 1; number < 100; number++) {
        if (number == 1)
            snprintf(out, OS_NAME_MAX + 1, "%s.txt", wanted);
        else
            snprintf(out, OS_NAME_MAX + 1, "%s %d.txt", wanted, number);
        if (same_ignoring_case(out, n->name)) {
            memcpy(out + strlen(out) - 4, n->name + strlen(n->name) - 4, 4);
            return true;
        }
        note_path(path, out, NULL);
        if (os_look(path, &entry))
            continue;
        if (os_error() != OS_NOT_FOUND)
            return false;
        /* A .new without its .txt may be another note's only copy. */
        note_path(path, out, ".new");
        if (!os_look(path, &entry))
            return os_error() == OS_NOT_FOUND;
    }
    return false;
}

/* A .new file next to its note is a save that was cut short: the note is whole, the new file
 * maybe not. Without the note the new file is whole, and only the swap is missing. */
static void repair(const char *name)
{
    char path[PATH], note[PATH];
    os_entry_t entry;
    note_path(path, name, ".new");
    note_path(note, name, ".txt");
    if (os_look(note, &entry))
        os_remove(path);
    else if (os_error() == OS_NOT_FOUND)
        os_rename(path, note);
}

/* Read at most one chunk per frame before replacing the file. If somebody else changed
 * it, save our edits as a new note instead. Restore an interrupted swap before reusing .new. */
static bool check_original(notes_t *n)
{
    editor_t *e = &n->edit;
    char path[PATH], pending[PATH], bytes[1024];
    if (!e->file) {
        note_path(path, n->name, NULL);
        e->file = os_open(path, OS_READ);
        if (!e->file && os_error() == OS_NOT_FOUND) {
            note_path(pending, n->name, ".new");
            os_entry_t entry;
            if (!os_look(pending, &entry)) {
                if (os_error() != OS_NOT_FOUND)
                    return false;
                *n->name = 0;
                return true;
            }
            if (!os_rename(pending, path))
                return false;
            e->file = os_open(path, OS_READ);
        }
        if (!e->file)
            return false;
        e->checking = true;
        e->checksum = EMPTY_NOTE;
        e->done = 0;
    }
    for (size_t read = 0; read < CHUNK; read += sizeof bytes) {
        size_t got = os_read(e->file, bytes, sizeof bytes);
        if (got < sizeof bytes && os_error() != OS_OK)
            return false;
        for (size_t i = 0; i < got; i++)
            e->checksum = add_byte(e->checksum, bytes[i]);
        e->done += (uint16_t)got;
        if (got < sizeof bytes || e->done > TEXT_MAX)
            break;
        if (read + got == CHUNK)
            return true;
    }
    bool closed = os_close(e->file);
    e->file = NULL;
    e->checking = false;
    if (!closed)
        return false;
    if (e->done > TEXT_MAX || e->checksum != e->original)
        *n->name = 0;
    return true;
}

/* Gives the file the name of the title, or makes it, then opens name.new for the text. */
static bool start_saving(notes_t *n)
{
    editor_t *e = &n->edit;
    char wanted[TITLE_MAX + 1], name[OS_NAME_MAX + 1], from[PATH], to[PATH];
    if (!wanted_name(e, wanted)) {
        n->dirty = *n->name;
        if (!n->dirty)
            return true;
    } else {
        if (!os_make_folder("/notes") && os_error() != OS_EXISTS)
            return false;
        if (!free_name(n, wanted, name))
            return false;
        note_path(to, name, NULL);
        if (!*n->name) {
            os_file_t *file = os_open(to, OS_WRITE);
            if (!file || !os_close(file))
                return false;
            e->original = EMPTY_NOTE;
            strcpy(n->name, name);
        } else if (strcmp(name, n->name)) {
            note_path(from, n->name, NULL);
            if (os_rename(from, to))
                strcpy(n->name, name);
            else if (os_error() == OS_NO_CARD)
                return false;
        }
    }
    note_path(to, n->name, ".new");
    e->file = os_open(to, OS_WRITE);
    e->checksum = EMPTY_NOTE;
    e->done = e->title_end < length(e) ? e->title_end + 1 : length(e);
    return e->file;
}

static bool write_part(editor_t *e, uint16_t from, uint16_t to)
{
    uint16_t split = e->gap, shift = e->after - e->gap;
    if (from < split && !os_write(e->file, e->text + from, (to < split ? to : split) - from))
        return false;
    from = from > split ? from : split;
    return to <= from || os_write(e->file, e->text + from + shift, to - from);
}

/* Writes the next part. The new text goes to name.new, which takes the place of name.txt only
 * when all of it is on the card, so there is always one whole version. */
static void save_step(notes_t *n, int64_t now)
{
    editor_t *e = &n->edit;
    char path[PATH], new_path[PATH];
    if (*n->name && (!e->file || e->checking)) {
        if (!check_original(n))
            return stop_saving(n, now);
        if (e->checking)
            return;
    }
    if (!e->file && !start_saving(n))
        return stop_saving(n, now);
    if (!e->file)
        return;
    uint16_t end = length(e), to = end - e->done > CHUNK ? e->done + CHUNK : end;
    if (!write_part(e, e->done, to))
        return stop_saving(n, now);
    for (uint16_t i = e->done; i < to; i++)
        e->checksum = add_byte(e->checksum, at(e, i));
    e->done = to;
    if (to < end)
        return;
    bool written = os_close(e->file);
    e->file = NULL;
    note_path(path, n->name, NULL);
    note_path(new_path, n->name, ".new");
    if (!written || (!os_remove(path) && os_error() != OS_NOT_FOUND))
        return stop_saving(n, now);
    e->original = e->checksum;
    if (!os_rename(new_path, path))
        return stop_saving(n, now);
    n->dirty = false;
    n->problem = OS_OK;
}

static bool save_now(notes_t *n, int64_t now)
{
    for (int i = 0; n->dirty && !n->read_only && i < 2 * (BUFFER / CHUNK + 2); i++) {
        save_step(n, now);
        if (n->problem && !n->edit.file)
            break;
    }
    return !n->dirty || n->read_only;
}

/* --- The list --- */

static const char *name_of(const list_t *l, int i)
{
    return (const char *)l->pool + l->order[i] + 4;
}

static uint32_t date_of(const list_t *l, int i)
{
    uint32_t date;
    memcpy(&date, l->pool + l->order[i], 4);
    return date;
}

static bool newer(const list_t *l, int i, uint32_t date, const char *name)
{
    uint32_t other = date_of(l, i);
    return other != date ? other > date : strcmp(name_of(l, i), name) < 0;
}

static void forget_previews(list_t *l)
{
    for (int i = 0; i < 3; i++)
        l->preview_of[i] = -1;
}

static void drop(list_t *l, int i)
{
    uint16_t at = l->order[i], size = (uint16_t)(5 + strlen(name_of(l, i)));
    memmove(l->pool + at, l->pool + at + size, l->used - at - size);
    l->used -= size;
    memmove(l->order + i, l->order + i + 1, (size_t)(l->count - i - 1) * sizeof *l->order);
    l->count--;
    for (int k = 0; k < l->count; k++)
        if (l->order[k] > at)
            l->order[k] -= size;
    forget_previews(l);
}

/* Keeps a note in date order. When memory runs out the oldest notes are not kept. */
static void keep(list_t *l, const os_entry_t *entry)
{
    uint16_t size = (uint16_t)(5 + strlen(entry->name));
    int low = 0, high = l->count;
    while (low < high) {
        int middle = (low + high) / 2;
        if (newer(l, middle, entry->changed, entry->name))
            low = middle + 1;
        else
            high = middle;
    }
    while (l->count == NOTES_MAX || l->used + size > POOL) {
        l->hidden++;
        if (low == l->count)
            return;
        drop(l, l->count - 1);
    }
    memcpy(l->pool + l->used, &entry->changed, 4);
    memcpy(l->pool + l->used + 4, entry->name, size - 4);
    memmove(l->order + low + 1, l->order + low, (size_t)(l->count - low) * sizeof *l->order);
    l->order[low] = l->used;
    l->used += size;
    l->count++;
}

static void start_list(notes_t *n)
{
    list_t *l = &n->list;
    memset(l, 0, sizeof *l);
    forget_previews(l);
    n->screen = LIST;
    n->full = true;
    n->read_only = n->cut_short = false;
    n->problem = OS_OK;
    list_typing();
}

/* The folder is read, or could not be. The picture changes only with the reason. */
static void scan_end(notes_t *n, os_error_t error)
{
    list_t *l = &n->list;
    n->full |= error != l->error;
    l->error = error;
    l->state = error ? UNREADABLE : READY;
}

static void scan_step(notes_t *n)
{
    list_t *l = &n->list;
    os_entry_t entry;
    if (!l->folder)
        l->folder = os_folder_open("/notes");
    if (!l->folder)
        return scan_end(n, os_error() == OS_NOT_FOUND ? OS_OK : os_error());
    for (int i = 0; i < SCAN; i++) {
        if (!os_folder_next(l->folder, &entry)) {
            os_folder_close(l->folder);
            l->folder = NULL;
            scan_end(n, os_error());
            break;
        }
        if (entry.folder || entry.name[0] == '.')
            continue;
        if (ends_with(entry.name, ".new"))
            snprintf(l->stray, sizeof l->stray, "%s", entry.name);
        else if (ends_with(entry.name, ".txt"))
            keep(l, &entry);
    }
    if (l->state == READY && *l->stray && n->repairs < 8) {
        n->repairs++;
        repair(l->stray);
        start_list(n);
        return;
    }
    if (l->state != READY)
        return;
    for (int i = 0; i < l->count; i++)
        if (!strcmp(name_of(l, i), n->name))
            l->selected = (int16_t)i;
    l->first = l->selected > 1 ? l->selected - 1 : 0;
    n->full = true;
}

/* The first line with text, without the box of an item. */
static void read_preview(list_t *l, int row, int i)
{
    char path[PATH], head[160], *out = l->preview[row];
    *out = 0;
    l->preview_of[row] = l->order[i];
    note_path(path, name_of(l, i), NULL);
    os_file_t *file = os_open(path, OS_READ);
    if (!file)
        return;
    size_t size = os_read(file, head, sizeof head), p = 0;
    os_close(file);
    while (p < size) {
        size_t end = p;
        while (end < size && head[end] != '\n' && head[end] != '\r')
            end++;
        if (end - p >= 6 && !memcmp(head + p, "- [", 3) && !memcmp(head + p + 4, "] ", 2))
            p += 6;
        while (p < end && head[p] == ' ')
            p++;
        if (p < end) {
            size_t n = end - p < PREVIEW - 1 ? end - p : PREVIEW - 1;
            while (n < end - p && n && (head[p + n] & 0xC0) == 0x80)
                n--;
            memcpy(out, head + p, n);
            out[n] = 0;
            return;
        }
        p = end + 1;
    }
}

static void delete_selected(notes_t *n)
{
    list_t *l = &n->list;
    char path[PATH];
    note_path(path, name_of(l, l->selected), NULL);
    l->confirm = false;
    if (!os_remove(path)) {
        n->notice = NOT_DELETED;
        return;
    }
    drop(l, l->selected);
    if (l->selected == l->count && l->selected > 0)
        l->selected--;
    if (l->first > 0 && l->first + 3 > l->count)
        l->first--;
    n->full = true;
}

static void new_note(notes_t *n, const char *typed, uint16_t size, int64_t now)
{
    editor_t *e = &n->edit;
    memset(e, 0, sizeof *e);
    e->after = BUFFER;
    e->want_x = -1;
    e->shown_cursor_row = -1;
    *n->name = 0;
    n->read_only = n->cut_short = n->loading = false;
    n->problem = OS_OK;
    n->screen = EDIT;
    n->full = true;
    n->title_width = 0;
    os_typing(true);
    insert(n, typed, size);
    changed(n, now);
}

static void list_key(notes_t *n, const os_key_t *key, const char typed[3], size_t size, int64_t now)
{
    list_t *l = &n->list;
    if (l->confirm) {
        if (key->code == OS_KEY_LEFT || key->code == OS_KEY_RIGHT) {
            l->yes = key->code == OS_KEY_RIGHT;
            return;
        }
        if (key->code == OS_KEY_ENTER && l->yes)
            delete_selected(n);
        l->confirm = false;
        list_typing();
        return;
    }
    if (l->state != READY)
        return;
    if (key->code == OS_KEY_UP && l->selected > 0)
        l->selected--;
    else if (key->code == OS_KEY_DOWN && l->selected + 1 < l->count)
        l->selected++;
    else if (key->code == OS_KEY_BACKSPACE && l->count && key->kind == OS_PRESS) {
        l->confirm = true;
        l->yes = false;
        os_typing(false);
    } else if (key->code == OS_KEY_ENTER && l->count && key->kind == OS_PRESS) {
        char name[OS_NAME_MAX + 1];
        snprintf(name, sizeof name, "%s", name_of(l, l->selected));
        n->cursor = -1;
        n->screen = EDIT;
        os_typing(true);
        open_note(n, name);
        if (!n->loading)
            start_list(n);
    } else if (size && key->code != OS_KEY_ENTER && key->kind == OS_PRESS)
        new_note(n, typed, (uint16_t)size, now);
    if (l->selected < l->first)
        l->first = l->selected;
    if (l->selected > l->first + 2)
        l->first = l->selected - 2;
}

/* --- The app --- */

static void measure(notes_t *n)
{
    for (int c = 32; c < 127; c++) {
        char one = (char)c;
        n->ascii[0][c - 32] = (uint8_t)gfx_text_width(font_of(TITLE), &one, 1, 0);
        n->ascii[1][c - 32] = (uint8_t)gfx_text_width(font_of(PLAIN), &one, 1, 0);
    }
}

static void open(void *app, int64_t now)
{
    notes_t *n = app;
    place_t place = {0};
    n->key_at = now;
    measure(n);
    n->edit.shown_cursor_row = -1;
    if (os_load("place", &place, sizeof place) != sizeof place || place.version != PLACE_VERSION ||
        !memchr(place.name, 0, sizeof place.name) || place.screen > EDIT)
        memset(&place, 0, sizeof place);
    snprintf(n->name, sizeof n->name, "%s", place.name);
    start_list(n);
    if (place.screen == EDIT && ends_with(n->name, ".txt")) {
        repair(n->name);
        n->screen = EDIT;
        n->cursor = place.cursor;
        os_typing(true);
        open_note(n, place.name);
        if (!n->loading)
            start_list(n);
    }
}

static void close(void *app)
{
    notes_t *n = app;
    place_t place = {PLACE_VERSION, n->screen, 0, ""};
    if (n->screen == LIST) {
        if (n->list.folder)
            os_folder_close(n->list.folder);
        if (n->list.count)
            snprintf(place.name, sizeof place.name, "%s", name_of(&n->list, n->list.selected));
    } else if (n->loading) {
        os_close(n->edit.file);
        place.cursor = (uint16_t)(n->cursor >= 0 ? n->cursor : 0);
    } else {
        save_now(n, 0);
        place.cursor = n->edit.gap;
    }
    if (n->screen == EDIT)
        snprintf(place.name, sizeof place.name, "%s", n->name);
    os_save("place", &place, sizeof place);
}

static void edit_key(notes_t *n, const os_key_t *key, const char typed[3], size_t size, int64_t now)
{
    editor_t *e = &n->edit;
    bool edited = false;
    int code = key->code;
    if (code == OS_KEY_ESC) {
        if (n->loading) {
            os_close(e->file);
            n->loading = false;
        } else if (!save_now(n, now)) {
            return;
        }
        start_list(n);
        return;
    }
    if (n->loading)
        return;
    if (code != OS_KEY_UP && code != OS_KEY_DOWN)
        e->want_x = -1;
    if (code == OS_KEY_UP || code == OS_KEY_DOWN)
        up_down(n, code == OS_KEY_UP ? -1 : 1);
    else if (code == OS_KEY_LEFT)
        left(e);
    else if (code == OS_KEY_RIGHT)
        right(e);
    else if (n->read_only)
        return;
    else if (code == OS_KEY_ENTER)
        edited = enter(n);
    else if (code == OS_KEY_TAB)
        edited = key->kind == OS_PRESS && tab(n);
    else if (code == OS_KEY_BACKSPACE)
        edited = backspace(e);
    else if (code == OS_KEY_DELETE)
        edited = delete_next(e);
    else if (size)
        edited = insert(n, typed, (uint16_t)size);
    if (edited)
        changed(n, now);
    fix_cursor(e);
    settle(n);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    notes_t *n = app;
    os_key_t meant = *key;
    if (n->screen == LIST && !n->list.confirm)
        meant = list_key_of(key);
    key = &meant;
    char typed[3];
    size_t size = os_key_text(key, typed);
    if (key->kind == OS_RELEASE)
        return true;
    n->key_at = now;
    n->notice = QUIET;
    if (n->screen == LIST && key->code == OS_KEY_ESC && !n->list.confirm)
        return false;
    if (n->screen == EDIT)
        edit_key(n, key, typed, size, now);
    else
        list_key(n, key, typed, size, now);
    n->notice_until = now + NOTICE;
    return true;
}

/* --- Drawing --- */

static void strip(const notes_t *n, gfx_surface_t *s)
{
    static const text_t messages[] = {TEXT_SAVE_CARD, TEXT_SAVE_FULL, TEXT_RETRY, TEXT_FULL,
                                      TEXT_DELETE_FAILED, TEXT_INCOMPLETE, TEXT_TOO_LONG};
    gfx_rect(s, 0, STRIP, GFX_W, GFX_ROWS - STRIP, ink(black));
    text(s, 12, 129, say(messages[strip_id(n) - 1]), OS_FONT_12_BOLD, GFX_LEFT, yellow);
}

/* The date next to the title. True when it changed, and with it the room for the title. */
static bool set_date(notes_t *n)
{
    char date[sizeof n->date] = "", day[20];
    uint32_t seconds = n->changed ? n->changed : clock_seconds();
    if (seconds) {
        day_month(seconds, day, sizeof day, this_year());
        text_weekday_date(os_language(), date, sizeof date,
                          say(weekdays[(seconds / 86400 + 3) % 7]), day);
    }
    if (n->title_width && !strcmp(date, n->date))
        return false;
    strcpy(n->date, date);
    int width = gfx_text_width(os_font(OS_FONT_12_BOLD), date, strlen(date), 0);
    n->title_width = (int16_t)(GFX_W - 24 - 10 - width);
    if (!n->edit.top_line)
        n->edit.top = 0;
    return true;
}

static void paint_row(const notes_t *n, gfx_surface_t *s, const row_t *r, const char *bytes,
                      int size, gfx_rect_t band, int cursor)
{
    int x = left_of(r->kind), y = r->baseline;
    gfx_style_t style = {font_of(r->kind), GFX_LEFT, 0, ink(r->kind == DONE ? done_ink : black)};
    gfx_surface_clip(s, &band);
    gfx_clear(s, ink(yellow).value);
    if (r->text != r->start) {
        gfx_round(s,
                  &(gfx_round_t){GFX_FX(12), GFX_FX(y - 11), GFX_FX(13), GFX_FX(13), GFX_FX(3.2)},
                  ink(black));
        if (r->kind == ITEM)
            gfx_round(s,
                      &(gfx_round_t){GFX_FX(14), GFX_FX(y - 9), GFX_FX(9), GFX_FX(9), GFX_FX(1.6)},
                      ink(yellow));
        else
            gfx_polyline(s,
                         (gfx_point_t[]){{GFX_FX(15.2), GFX_FX(y - 4.2)},
                                         {GFX_FX(17.6), GFX_FX(y - 1.8)},
                                         {GFX_FX(21.9), GFX_FX(y - 7.1)}},
                         3, GFX_FX(1.8), ink(yellow));
    }
    int w = gfx_text(s, x, y, bytes, (size_t)size, &style);
    if (r->kind == DONE && size)
        gfx_round(s, &(gfx_round_t){GFX_FX(32), GFX_FX(y - 5), GFX_FX(w + 2), GFX_FX(1.5), 0},
                  ink(done_ink));
    if (r->start == 0)
        text(s, GFX_W - 12, y, n->date, OS_FONT_12_BOLD, GFX_RIGHT, dim);
    if (cursor >= 0 && r->kind == TITLE)
        gfx_rect(s, cursor, y - 16, 2, 21, ink(black));
    else if (cursor >= 0)
        gfx_rect(s, cursor, y - 13, 2, 17, ink(black));
    gfx_surface_clip(s, NULL);
}

static bool cursor_shown(const notes_t *n, int64_t now)
{
    int64_t idle = now - n->key_at - STEADY;
    return !n->read_only && (idle < 0 || idle >= BLINK_FOR || (idle / BLINK) % 2 == 0);
}

static void widen(int *x0, int *x1, int from, int to)
{
    *x0 = from < *x0 ? from : *x0;
    *x1 = to > *x1 ? to : *x1;
}

/* The columns of a row whose text changed: from the first different character to the end of the
 * longer text, with room for glyphs that reach past their advance. */
static void compare(const shown_t *was, const row_t *r, const char *bytes, int size, int *x0,
                    int *x1)
{
    const gfx_font_t *font = font_of(r->kind);
    int same = 0, x = left_of(r->kind);
    if (was->length == size && !memcmp(was->bytes, bytes, (size_t)size))
        return;
    while (same < was->length && same < size && was->bytes[same] == bytes[same])
        same++;
    while (same > 0 && same < size && (bytes[same] & 0xC0) == 0x80)
        same--;
    int old_w = gfx_text_width(font, was->bytes, was->length, 0);
    int new_w = gfx_text_width(font, bytes, (size_t)size, 0);
    widen(x0, x1, x + gfx_text_width(font, bytes, (size_t)same, 0) - 3,
          x + (old_w > new_w ? old_w : new_w) + 4);
}

/* Draws the rows that changed, and in them only the columns that changed. */
static void draw_editor(notes_t *n, gfx_surface_t *s, int64_t now)
{
    editor_t *e = &n->edit;
    row_t rows[ROWS];
    bool full = set_date(n);
    full |= n->full || strip_id(n) != n->shown_strip;
    if (full)
        settle(n);
    int count = layout(n, rows), k = find_cursor(e, rows, count);
    bool cursor_on = k >= 0 && cursor_shown(n, now);
    full |= count != e->shown_rows;
    for (int i = 0; i < count; i++)
        full |= e->shown[i].baseline != rows[i].baseline || e->shown[i].kind != rows[i].kind;
    if (full) {
        gfx_clear(s, ink(yellow).value);
        if (strip_id(n))
            strip(n, s);
    }
    for (int i = 0; i < count; i++) {
        const row_t *r = &rows[i];
        shown_t *was = &e->shown[i];
        char bytes[ROW_BYTES];
        int size = r->end - r->text, x0 = GFX_W, x1 = 0, cursor = -1;
        for (int b = 0; b < size; b++)
            bytes[b] = at(e, (uint16_t)(r->text + b));
        int marks = (r->text != r->start) | (r->start == 0) << 1;
        if (full || was->marks != marks)
            widen(&x0, &x1, 0, GFX_W);
        else
            compare(was, r, bytes, size, &x0, &x1);
        if (e->shown_cursor_row == i)
            widen(&x0, &x1, e->shown_cursor_x - 1, e->shown_cursor_x + 4);
        if (cursor_on && k == i) {
            cursor = cursor_x(n, r);
            widen(&x0, &x1, cursor - 1, cursor + 4);
        }
        int top = band_top(rows, i), bottom = i + 1 < count ? band_top(rows, i + 1) : limit(n);
        if (bottom == GFX_H)
            bottom = GFX_ROWS;
        if (x0 < x1)
            paint_row(n, s, r, bytes, size,
                      (gfx_rect_t){(int16_t)x0, (int16_t)top, (int16_t)(x1 - x0),
                                   (int16_t)(bottom - top)},
                      cursor);
        was->baseline = r->baseline;
        was->kind = r->kind;
        was->marks = (uint8_t)marks;
        was->length = (uint8_t)size;
        memcpy(was->bytes, bytes, (size_t)size);
    }
    e->shown_rows = (int8_t)count;
    e->shown_cursor_row = (int8_t)(cursor_on ? k : -1);
    e->shown_cursor_x = (int16_t)(cursor_on ? cursor_x(n, &rows[k]) : 0);
    n->shown_strip = (uint8_t)strip_id(n);
    n->full = false;
}

/* Keep and Delete under the question, the chosen one on a yellow pill. */
static void choices(gfx_surface_t *s, int y, bool yes)
{
    const char *two[] = {say(TEXT_KEEP), say(TEXT_DELETE)};
    for (int i = 0, x = 12; i < 2; i++) {
        int w = gfx_text_width(os_font(OS_FONT_12_BOLD), two[i], strlen(two[i]), 0);
        if (i == yes)
            gfx_round(
                s, &(gfx_round_t){GFX_FX(x), GFX_FX(y - 11), GFX_FX(w + 12), GFX_FX(14), GFX_FX(5)},
                ink(yellow));
        text(s, x + 6, y, two[i], OS_FONT_12_BOLD, GFX_LEFT, i == yes ? black : pale);
        x += w + 16;
    }
}

static uint32_t row_sign(const list_t *l, int row)
{
    int i = l->first + row;
    if (i >= l->count)
        return 0;
    return ((uint32_t)l->order[i] + 1) | (uint32_t)(i == l->selected) << 16 |
           (uint32_t)(i == l->selected && l->confirm) << 17 |
           (uint32_t)(l->preview_of[row] >= 0) << 18 | (uint32_t)l->yes << 19;
}

static void draw_row(const list_t *l, gfx_surface_t *s, int row)
{
    int i = l->first + row, y = 33 + row * 33;
    bool on = i == l->selected;
    uint32_t main = on ? yellow : black, second = on ? pale : dim;
    gfx_surface_clip(s,
                     &(gfx_rect_t){0, (int16_t)y, GFX_W, (int16_t)(row == 2 ? GFX_ROWS - y : 33)});
    gfx_clear(s, ink(yellow).value);
    if (i < l->count) {
        gfx_style_t title = {os_font(OS_FONT_15_BOLD), GFX_LEFT, 0, ink(main)};
        gfx_style_t small = {os_font(OS_FONT_12), GFX_LEFT, 0, ink(second)};
        const char *name = name_of(l, i), *line = l->preview[row];
        size_t size = strlen(name) - 4;
        char date[24];
        int room = GFX_W - 24;
        if (on)
            gfx_round(s, &(gfx_round_t){GFX_FX(4), GFX_FX(y), GFX_FX(232), GFX_FX(31), GFX_FX(9)},
                      ink(black));
        if (on && l->confirm) {
            name = say(TEXT_CONFIRM);
            size = strlen(name);
            line = "";
            choices(s, y + 27, l->yes);
        } else {
            when(date_of(l, i), date, sizeof date);
            text(s, GFX_W - 12, y + 14, date, OS_FONT_12_BOLD, GFX_RIGHT, second);
            room -= gfx_text_width(os_font(OS_FONT_12_BOLD), date, strlen(date), 0) + 8;
        }
        gfx_text_ellipsis(s, 12, y + 14, name, size, room, &title);
        gfx_text_ellipsis(s, 12, y + 27, line, strlen(line), GFX_W - 24, &small);
    }
    gfx_surface_clip(s, NULL);
}

static void draw_list(notes_t *n, gfx_surface_t *s)
{
    list_t *l = &n->list;
    char count[40] = "";
    unsigned total = (unsigned)l->count + l->hidden;
    bool drew = n->full || strip_id(n) != n->shown_strip;
    if (l->hidden)
        text_shown(os_language(), count, sizeof count, l->count, total);
    else if (total)
        text_notes(os_language(), count, sizeof count, total);
    if (drew) {
        memset(l->shown, 0xFF, sizeof l->shown);
        gfx_clear(s, ink(yellow).value);
    }
    uint32_t head = total | (uint32_t)l->state << 24;
    if (head != l->shown[3]) {
        gfx_rect(s, 0, 0, GFX_W, 33, ink(yellow));
        text(s, 12, 24, say(TEXT_TITLE), OS_FONT_19_BOLD, GFX_LEFT, black);
        if (l->state == READY)
            text(s, GFX_W - 12, 24, count, OS_FONT_12_BOLD, GFX_RIGHT, dim);
        l->shown[3] = head;
    }
    if (l->state == READY && !l->count) {
        if (drew)
            notes_scene(s, NOTES_NONE);
    } else if (l->state == UNREADABLE && drew) {
        notes_scene(s, l->error == OS_NO_CARD ? NOTES_NO_CARD : NOTES_UNREADABLE);
    } else if (l->state == READY) {
        for (int row = 0; row < 3; row++) {
            int i = l->first + row;
            if (i < l->count && l->preview_of[row] != l->order[i])
                read_preview(l, row, i);
            if (row_sign(l, row) != l->shown[row]) {
                draw_row(l, s, row);
                drew = true;
            }
            l->shown[row] = row_sign(l, row);
        }
    }
    if (strip_id(n) && drew)
        strip(n, s);
    n->shown_strip = (uint8_t)strip_id(n);
    n->full = false;
}

static int64_t sooner(int64_t a, int64_t b)
{
    return a < b ? a : b;
}

/* Another edit may move the end of the typing pause past the retry time. */
static int64_t save_due(const notes_t *n)
{
    int64_t after_typing = n->edited + SAVE_AFTER;
    return after_typing > n->retry_at ? after_typing : n->retry_at;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    notes_t *n = app;
    int64_t next = OS_NEVER;
    if (n->notice && now >= n->notice_until)
        n->notice = QUIET;
    if (n->notice)
        next = n->notice_until;
    if (n->screen == LIST) {
        list_t *l = &n->list;
        if (l->state == UNREADABLE && now >= n->retry_at) {
            l->count = l->used = l->hidden = 0;
            l->state = SCANNING;
        }
        if (l->state == SCANNING) {
            scan_step(n);
            n->retry_at = now + RETRY;
        }
        draw_list(n, s);
        if (l->state == SCANNING)
            return now;
        return sooner(next, l->state == UNREADABLE ? n->retry_at : OS_NEVER);
    }
    if (n->loading) {
        load_step(n);
        if (n->loading) {
            gfx_clear(s, ink(yellow).value);
            return now;
        }
    }
    if (n->dirty && !n->read_only && (n->edit.file || now >= save_due(n)))
        save_step(n, now);
    draw_editor(n, s, now);
    if (n->edit.file)
        return now;
    if (n->dirty && !n->read_only)
        next = sooner(next, save_due(n));
    int64_t idle = now - n->key_at - STEADY;
    if (idle < BLINK_FOR && !n->read_only)
        next = sooner(next, idle < 0 ? now - idle : now + BLINK - idle % BLINK);
    return next;
}

const os_app_t app_notes = {SUMIOS_API, sizeof(notes_t), open, close, key, draw};
