/* A calendar: a month, three days and what comes next. An event is added by typing one line, such
 * as "wt 18:30 basen". Events live in /calendar/calendar.ics on the card, and other .ics files in
 * that folder are shown too, for reading only.
 *
 * Memory holds the events of a window of days around the one in view, as compact records, and
 * every occurrence is worked out from them when a view needs it. A file of any size is read in
 * steps between pictures. When the records run out, the events furthest from the day in view go
 * first and the window shrinks, so what is shown is always complete; moving beyond the window
 * reads the files again around the new day. */
/* Keep all six languages in the same page as the calendar. */
#ifdef __XTENSA__
#pragma GCC optimize("Os")
#endif

#include <stdio.h>
#include <string.h>

#include "../common/russian.h"
#include "calendar.h"
#include "sumios.h"
#include "text.h"

/* The only folder the app reads and writes. */
#define FOLDER "/calendar"

enum {
    EVENTS_MAX = 400,
    POOL = 10240,      /* Titles and exdates. */
    FILES_MAX = 8,     /* calendar.ics and seven more. */
    CHUNK = 2048,      /* Bytes read at a time, */
    CHUNKS = 4,        /* this many times per picture, which takes a few ms. */
    SCAN = 16,         /* Folder entries per picture. */
    WINDOW = 400,      /* Days kept on each side of the day in view. */
    AHEAD = 366,       /* Days Upcoming looks ahead. */
    SEEN_MAX = 40,     /* Occurrences a view shows at most. */
    BLOCK_MAX = 16384, /* The longest event whose whole title is read back. */
    PATH = sizeof FOLDER + OS_NAME_MAX + 1,
    TEXT_MAX = 900,
    CLOSE_MAX = 64 * 1024, /* Bytes close() still copies or reads to finish what it began. */
    PLACE_VERSION = 3,
    SECOND = 1000000,
    RETRY = 2 * SECOND, /* How often the card is looked at again after a problem. */
};

enum { MONTH_VIEW, DAYS_VIEW, NEXT_VIEW, DETAILS, ADD };
enum { IDLE, LISTING, READING };
enum { TYPING, COLOURS_ROW, SAVE_BUTTON };
enum { NO_JOB, NEW, CHANGE, DELETE };
enum { HEAD, BLOCK, INSERT, TAIL, SWAP, DONE };
/* Messages at the bottom of a view, the most important first. */
enum { QUIET, NOTICE_NO_CARD, NOTICE_UNREADABLE, NO_CLOCK, BROKEN, CROWDED, FILES };

static const char new_path[] = FOLDER "/calendar.new";

static const uint32_t white = 0xFFFFFF, black = 0x1F1F1F, grey = 0x5F6368, line_grey = 0xDDE0E4,
                      outside = 0x6E7379, blue = 0x1B66D9, red = 0xD4372B;
static const uint32_t palette[COLOURS] = {0x1B66D9, 0xD4372B, 0x1B7F3B, 0xF5BF2B, 0x8A35B0};

typedef struct {
    int32_t start;
    int16_t event;
} seen_t;

typedef struct {
    os_file_t *from, *to;
    uint32_t at, cut, skip; /* [0, cut) stays, [cut, skip) goes or changes, the rest stays. */
    uint32_t size;          /* Of calendar.ics as it was read: all of it must be copied. */
    bool made; /* This job made calendar.new, which may go while the old file is whole. */
    uint8_t kind, phase, found; /* found: 1 when the block read back is the event opened, alone. */
    uint16_t text_size;
    char text[TEXT_MAX]; /* A new event, or the lines that replace those of an event. */
    cal_rewrite_t rewrite;
} job_t;

typedef struct {
    uint8_t version, screen, view, colour, original_colour, editing;
    int32_t chosen, today;
    /* The event being changed: where it was, and what makes sure it is still there. */
    uint32_t at, size, uid, title;
    int32_t start, length, replaces;
    char line[TYPED_MAX + 1], original[TYPED_MAX + 1];
} place_t;

/* The colours of up to three events on each day of the month, in order of time. */
typedef struct {
    int32_t grid;
    uint32_t version;
    uint8_t count[42];
    uint8_t colour[42][3];
    int32_t start[42][3];
} marks_t;

typedef struct {
    /* Events. Records and their text in the pool are in the same order. */
    cal_event_t events[EVENTS_MAX];
    uint32_t pool[POOL / 4];
    uint16_t count, used, moving; /* moving: events with a RECURRENCE-ID. */
    int32_t low, high, centre;    /* Every event that touches the days low to high is here. */
    uint32_t lost, broken, version, own_lost, own_broken;

    /* Files. files[0] is calendar.ics, whether it is there or not. */
    char files[FILES_MAX][OS_NAME_MAX + 1];
    uint8_t file_count, file_at, reading;
    bool own_exists, only_own, too_many_files, notice_away, check_edit, retrying;
    /* listed_whole: the folder was listed to its end. own_whole: calendar.ics was read to the
     * size the listing gave, without an error. */
    bool listed_whole, own_whole;
    char own_last; /* The last byte of calendar.ics. */
    uint32_t own_end, own_size, own_changed, total, done;
    uint8_t pending, tries; /* A change that waits for the files to be read, and how often. */
    int64_t retry_at;       /* When to look at the card again after a problem. */
    os_folder_t *folder;
    os_file_t *file;
    os_error_t problem;
    cal_reader_t reader;
    char chunk[CHUNK];
    job_t job;
    bool saving;
    os_error_t failed; /* Why the last change was not saved, OS_OK when it was. */

    /* The clock. */
    bool clock;
    int32_t today;
    int16_t minute;
    int8_t second;
    int16_t zone;
    int64_t last_now;

    /* Screens. */
    uint8_t screen, view, focus, colour;
    bool from_month, asking, full, top_changed;
    bool yes; /* Delete is chosen in the question. */
    int32_t chosen;
    int16_t selected, scroll, first_row;
    seen_t seen[SEEN_MAX];
    uint8_t seen_count;
    int32_t shown_grid, shown_chosen, shown_today;
    marks_t marks; /* Of the last month drawn with every file read. */
    uint32_t shown_version, drawn_version;
    uint8_t shown_screen;
    int16_t shown_minute;

    /* The line, and when an event is changed, what it said at first. */
    char line[TYPED_MAX + 1];
    cal_line_t parsed, original;
    char original_line[TYPED_MAX + 1];
    uint8_t original_colour;
    bool editing;
    int32_t said_length; /* The length the line said at first. */

    /* The event on the details screen. */
    cal_event_t opened;
    int32_t opened_start;
    uint32_t opened_title; /* A hash of its title. */
    char title[VALUE_MAX];
} cal_t;

_Static_assert(TEXT_MONTH_12 == TEXT_MONTH_1 + 11 && TEXT_OF_MONTH_12 == TEXT_OF_MONTH_1 + 11 &&
                   TEXT_SHORT_MONTH_12 == TEXT_SHORT_MONTH_1 + 11 &&
                   TEXT_WEEKDAY_7 == TEXT_WEEKDAY_1 + 6 && TEXT_DAY_7 == TEXT_DAY_1 + 6,
               "names follow each other in en.json");

static const char *say(text_t id)
{
    return text_in(os_language(), id);
}

static gfx_ink_t ink(uint32_t rgb)
{
    return (gfx_ink_t){gfx_rgb((uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb), 255};
}

/* Black text on yellow, white on the others. */
static uint32_t ink_on(int colour)
{
    return colour == 3 ? black : white;
}

static int text(gfx_surface_t *s, int x, int y, const char *line, os_font_t font, uint32_t colour,
                gfx_align_t align, int width)
{
    gfx_style_t style = {os_font(font), align, 0, ink(colour)};
    return gfx_text_ellipsis(s, x, y, line, strlen(line), width, &style);
}

static int width_of(const char *line, os_font_t font)
{
    return gfx_text_width(os_font(font), line, strlen(line), 0);
}

static void round_rect(gfx_surface_t *s, float x, float y, float w, float h, float r, uint32_t c)
{
    gfx_round(s, &(gfx_round_t){GFX_FX(x), GFX_FX(y), GFX_FX(w), GFX_FX(h), GFX_FX(r)}, ink(c));
}

static void circle(gfx_surface_t *s, float x, float y, float r, uint32_t c)
{
    gfx_circle(s, GFX_FX(x), GFX_FX(y), GFX_FX(r), ink(c));
}

static int32_t day_of(int32_t minute)
{
    return minute / DAY - (minute % DAY < 0);
}

static int32_t days_long(const cal_event_t *e)
{
    return (e->length + DAY - 1) / DAY;
}

/* --- Events in memory --- */

static const char *title_of(const cal_t *c, const cal_event_t *e)
{
    return (const char *)c->pool + e->text;
}

static const int32_t *exdates_of(const cal_t *c, const cal_event_t *e)
{
    return (const int32_t *)((const char *)c->pool + e->text + ((e->title + 3) & ~3));
}

static uint16_t pool_size(const cal_event_t *e)
{
    return (uint16_t)(((e->title + 3) & ~3) + 4 * e->exdates);
}

static int32_t first_day(const cal_event_t *e)
{
    return day_of(e->start);
}

static int32_t last_day(const cal_event_t *e)
{
    if (e->freq == ONCE || e->flags & ODD_RULE)
        return day_of(e->start + (e->length ? e->length - 1 : 0));
    return e->until == INT32_MAX ? INT32_MAX : day_of(e->until) + days_long(e);
}

static int32_t distance(const cal_t *c, const cal_event_t *e)
{
    int32_t first = first_day(e), last = last_day(e);
    return first > c->centre ? first - c->centre : last < c->centre ? c->centre - last : 0;
}

/* Leaves out everything beyond this event. False when it touches the centre itself. */
static bool shrink(cal_t *c, const cal_event_t *e)
{
    if (!distance(c, e))
        return false;
    if (first_day(e) > c->centre)
        c->high = first_day(e) - 1 < c->high ? first_day(e) - 1 : c->high;
    else
        c->low = last_day(e) + 1 > c->low ? last_day(e) + 1 : c->low;
    return true;
}

static void drop(cal_t *c, int i)
{
    char *pool = (char *)c->pool;
    c->moving -= c->events[i].replaces != NO_MINUTE;
    uint16_t at = c->events[i].text, size = pool_size(&c->events[i]);
    memmove(pool + at, pool + at + size, (size_t)(c->used - at - size));
    c->used -= size;
    memmove(c->events + i, c->events + i + 1, (size_t)(c->count - i - 1) * sizeof *c->events);
    c->count--;
    for (int k = i; k < c->count; k++)
        c->events[k].text -= size;
}

static int farthest(const cal_t *c)
{
    int far = -1;
    for (int i = 0; i < c->count; i++)
        if (far < 0 || distance(c, &c->events[i]) > distance(c, &c->events[far]))
            far = i;
    return far;
}

static bool same_series(const cal_event_t *a, const cal_event_t *b)
{
    return a->uid == b->uid && a->file == b->file;
}

/* A repeating event and the events that replace some of its occurrences find each other, in
 * whichever order they come. */
static void link_moved(cal_t *c, cal_event_t *e)
{
    if (e->replaces != NO_MINUTE) {
        for (int i = 0; i < c->count; i++)
            if (c->events[i].replaces == NO_MINUTE && same_series(&c->events[i], e))
                c->events[i].flags |= MOVED;
        return;
    }
    for (int i = 0; i < c->count && c->moving && e->freq != ONCE; i++)
        if (c->events[i].replaces != NO_MINUTE && same_series(&c->events[i], e))
            e->flags |= MOVED;
}

static void found(void *context, const cal_found_t *f)
{
    static const uint8_t others[] = {2, 4, 1, 3, 0};
    cal_t *c = context;
    cal_event_t e = f->event;
    e.file = c->file_at;
    e.colour = (uint8_t)(f->colour >= 0 ? f->colour : e.file ? others[(e.file - 1) % 5] : 0);
    if (last_day(&e) < c->low || first_day(&e) > c->high)
        return;
    e.text = c->used;
    uint16_t size = pool_size(&e);
    while (c->count == EVENTS_MAX || c->used + size > POOL) {
        int far = farthest(c);
        if (far < 0 || distance(c, &c->events[far]) <= distance(c, &e)) {
            bool lost = !shrink(c, &e);
            c->lost += lost;
            c->own_lost += lost && e.file == 0;
            return;
        }
        shrink(c, &c->events[far]);
        drop(c, far);
        e.text = c->used;
    }
    char *pool = (char *)c->pool;
    memcpy(pool + c->used, f->title, e.title);
    memcpy(pool + c->used + ((e.title + 3) & ~3), f->exdates, 4u * e.exdates);
    c->used += size;
    link_moved(c, &e);
    c->moving += e.replaces != NO_MINUTE;
    c->events[c->count++] = e;
}

/* --- Occurrences --- */

static bool covers(const cal_event_t *e, int32_t start, int32_t day)
{
    int32_t end = start + (e->length > 0 ? e->length : 1);
    return start < (day + 1) * DAY && end > day * DAY;
}

/* Keeps the occurrence in c->seen, which is in order of time and holds the first SEEN_MAX. */
static void see(cal_t *c, int event, int32_t start)
{
    int at = c->seen_count;
    while (at > 0 && c->seen[at - 1].start > start)
        at--;
    if (at == SEEN_MAX)
        return;
    int move = c->seen_count - at - (c->seen_count == SEEN_MAX);
    memmove(c->seen + at + 1, c->seen + at, (size_t)move * sizeof *c->seen);
    c->seen[at] = (seen_t){start, (int16_t)event};
    c->seen_count += c->seen_count < SEEN_MAX;
}

/* Whether another event of the same file and UID takes the place of this occurrence. */
static bool replaced(const cal_t *c, const cal_event_t *e, int32_t start)
{
    for (int i = 0; i < c->count; i++)
        if (c->events[i].replaces == start && same_series(&c->events[i], e))
            return true;
    return false;
}

/* As cal_next, without the occurrences that other events replace. One that is cancelled only
 * takes its occurrence away. */
static bool next_of(const cal_t *c, const cal_event_t *e, int32_t from, int32_t *start)
{
    if (e->flags & CANCELLED && e->replaces != NO_MINUTE)
        return false;
    while (cal_next(e, exdates_of(c, e), from, start)) {
        if (!(e->flags & MOVED) || !replaced(c, e, *start))
            return true;
        from = day_of(*start) + 1;
    }
    return false;
}

/* Occurrences that touch the days from `first` up to `last`, or for Upcoming those that have not
 * ended at minute `after`. */
static void collect(cal_t *c, int32_t first, int32_t last, int32_t after)
{
    c->seen_count = 0;
    for (int i = 0; i < c->count; i++) {
        const cal_event_t *e = &c->events[i];
        int32_t start, from = first - days_long(e);
        for (int k = 0; k < 2 * SEEN_MAX && next_of(c, e, from, &start); k++) {
            if (day_of(start) > last)
                break;
            if (c->seen_count == SEEN_MAX && start >= c->seen[SEEN_MAX - 1].start)
                break;
            bool ended = start + (e->length > 0 ? e->length : 1) <= after;
            if (!ended && (covers(e, start, first) || day_of(start) >= first))
                see(c, i, start);
            from = day_of(start) + 1;
        }
    }
}

static void upcoming(cal_t *c)
{
    c->seen_count = 0;
    if (!c->clock)
        return;
    int32_t last = c->today + AHEAD < c->high ? c->today + AHEAD : c->high;
    collect(c, c->today, last, c->today * DAY + c->minute);
}

/* --- Words for days and times --- */

static void clock_text(int minute, char *out, size_t size)
{
    snprintf(out, size, "%d:%02d", minute / 60, minute % 60);
}

/* "wtorek, 22 grudnia", with the year when it is not this one. */
static void long_date(const cal_t *c, int32_t day, char *out, size_t size, int room)
{
    int y, m, d, this_year = 0, tm, td;
    cal_date(day, &y, &m, &d);
    if (c->clock)
        cal_date(c->today, &this_year, &tm, &td);
    const char *weekday = say((text_t)(TEXT_DAY_1 + cal_weekday(day)));
    const char *month = say((text_t)(TEXT_OF_MONTH_1 + m - 1));
    if (room) {
        if (y == this_year)
            text_date(os_language(), out, size, weekday, d, month);
        else
            text_date_year(os_language(), out, size, weekday, d, month, y);
        if (gfx_text_width(os_font(OS_FONT_14), out, strlen(out), 0) <= room)
            return;
    }
    /* Drop the weekday for narrow rows and after "until", which changes its case. */
    if (y == this_year)
        text_day_month(os_language(), out, size, d, month);
    else
        text_day_month_year(os_language(), out, size, d, month, y);
}

/* "dziś", "jutro" or "wt 22 gru". */
static void short_date(const cal_t *c, int32_t day, char *out, size_t size)
{
    int y, m, d;
    cal_date(day, &y, &m, &d);
    if (c->clock && day == c->today)
        snprintf(out, size, "%s", say(TEXT_TODAY));
    else if (c->clock && day == c->today + 1)
        snprintf(out, size, "%s", say(TEXT_TOMORROW));
    else
        text_date(os_language(), out, size, say((text_t)(TEXT_WEEKDAY_1 + cal_weekday(day))), d,
                  say((text_t)(TEXT_SHORT_MONTH_1 + m - 1)));
}

/* An interval of 1 has a text of its own: in Russian the form for 1 also counts 21. */
static void repeat_text(int freq, int interval, char *out, size_t size)
{
    static const text_t each[] = {TEXT_EACH_DAY, TEXT_EACH_WEEK, TEXT_EACH_MONTH, TEXT_EACH_YEAR};
    const char *l = os_language();
    *out = 0;
    if (freq != ONCE && interval == 1)
        snprintf(out, size, "%s", say(each[freq - DAILY]));
    else if (freq == DAILY)
        text_every_day(l, out, size, interval);
    else if (freq == WEEKLY)
        text_every_week(l, out, size, interval);
    else if (freq == MONTHLY)
        text_every_month(l, out, size, interval);
    else if (freq == YEARLY)
        text_every_year(l, out, size, interval);
}

static void length_text(int minutes, char *out, size_t size)
{
    const char *l = os_language();
    if (minutes < 60)
        text_minutes(l, out, size, minutes);
    else if (minutes % 60)
        text_hours_minutes(l, out, size, minutes / 60, minutes % 60);
    else
        text_hours(l, out, size, minutes / 60);
}

/* --- Reading the files --- */

static bool ends_with_ics(const char *name)
{
    size_t n = strlen(name);
    return n > 4 && name[n - 4] == '.' && (name[n - 3] | 32) == 'i' && (name[n - 2] | 32) == 'c' &&
           (name[n - 1] | 32) == 's';
}

/* Names on a FAT card match whatever their case: "Calendar.ics" is calendar.ics. */
static bool same_name(const char *a, const char *b)
{
    for (; *a && (*a | (*a >= 'A' && *a <= 'Z' ? 32 : 0)) == *b; a++, b++)
        ;
    return !*a && !*b;
}

static void path_of(const cal_t *c, int file, char out[PATH])
{
    snprintf(out, PATH, FOLDER "/%s", c->files[file]);
}

static void stop_reading(cal_t *c)
{
    if (c->folder)
        os_folder_close(c->folder);
    if (c->file)
        os_close(c->file);
    c->folder = NULL;
    c->file = NULL;
    c->reading = IDLE;
}

/* A calendar.new next to calendar.ics is a change that was cut short: the old file is whole.
 * Without calendar.ics the new one is whole, and only the swap is missing. The folder is listed,
 * as the names may come in any case. files[0] and files[1] are free before reading starts. */
static void repair(cal_t *c)
{
    char *own = c->files[0], *made = c->files[1], path[PATH];
    os_entry_t entry;
    os_folder_t *folder = os_folder_open(FOLDER);
    if (!folder)
        return;
    *own = *made = 0;
    bool whole = false;
    for (int i = 0; i < 1000; i++) {
        if (!os_folder_next(folder, &entry)) {
            whole = os_error() == OS_OK;
            break;
        }
        if (!entry.folder && !*own && same_name(entry.name, "calendar.ics"))
            strcpy(own, entry.name);
        if (!entry.folder && !*made && same_name(entry.name, "calendar.new"))
            strcpy(made, entry.name);
    }
    os_folder_close(folder);
    if (!whole || !*made)
        return;
    snprintf(path, sizeof path, FOLDER "/%s", made);
    if (*own)
        os_remove(path);
    else
        os_rename(path, FOLDER "/calendar.ics");
}

/* Reads every file again, keeping the days around `centre`. */
static void start_reading(cal_t *c, int32_t centre)
{
    stop_reading(c);
    /* Before every listing, so that a swap cut short is never taken for a missing file. Never
     * while a change is written. */
    if (!c->job.to)
        repair(c);
    c->count = c->used = c->moving = 0;
    c->lost = c->broken = c->total = c->done = 0;
    c->own_lost = c->own_broken = c->own_end = c->own_size = c->own_changed = 0;
    c->own_last = '\n';
    c->own_whole = c->listed_whole = false;
    c->centre = centre;
    c->low = centre - WINDOW;
    c->high = centre + WINDOW;
    c->file_count = 1;
    c->own_exists = c->too_many_files = c->only_own = false;
    c->problem = OS_OK;
    strcpy(c->files[0], "calendar.ics");
    c->reading = LISTING;
}

/* Reads calendar.ics again after a change, and keeps the events of the other files. */
static void read_own_again(cal_t *c)
{
    char path[PATH];
    os_entry_t entry;
    path_of(c, 0, path);
    c->own_whole = false;
    c->own_exists = os_look(path, &entry);
    c->own_size = c->own_exists ? entry.size : 0;
    c->own_changed = c->own_exists ? entry.changed : 0;
    if (!c->own_exists && os_error() != OS_NOT_FOUND) {
        c->problem = os_error();
        c->listed_whole = false;
    }
    for (int i = c->count - 1; i >= 0; i--)
        if (c->events[i].file == 0)
            drop(c, i);
    /* What it found in calendar.ics last time is counted again. */
    c->broken -= c->own_broken;
    c->lost -= c->own_lost;
    c->own_broken = c->own_lost = c->own_end = 0;
    c->own_last = '\n';
    c->only_own = true;
    c->file_at = 0;
    c->total = c->done = 0;
    c->reading = READING;
}

static void list_step(cal_t *c)
{
    os_entry_t entry;
    if (!c->folder)
        c->folder = os_folder_open(FOLDER);
    if (!c->folder) {
        c->listed_whole = os_error() == OS_NOT_FOUND;
        if (!c->listed_whole)
            c->problem = os_error();
        c->reading = IDLE;
        c->version++;
        return;
    }
    for (int i = 0; i < SCAN; i++) {
        if (!os_folder_next(c->folder, &entry)) {
            c->listed_whole = os_error() == OS_OK;
            if (!c->listed_whole)
                c->problem = os_error();
            os_folder_close(c->folder);
            c->folder = NULL;
            c->file_at = 0;
            c->reading = READING;
            return;
        }
        if (entry.folder || entry.name[0] == '.' || !ends_with_ics(entry.name))
            continue;
        c->total += entry.size;
        if (same_name(entry.name, "calendar.ics")) {
            /* The name as the card gives it, for reading and writing. */
            if (!c->own_exists) {
                strcpy(c->files[0], entry.name);
                c->own_exists = true;
                c->own_size = entry.size;
                c->own_changed = entry.changed;
            }
            continue;
        }
        /* The others in order of name, whatever order the card gives. */
        int at = c->file_count;
        while (at > 1 && strcmp(c->files[at - 1], entry.name) > 0)
            at--;
        if (c->file_count == FILES_MAX) {
            c->too_many_files = true;
            if (at == FILES_MAX)
                continue;
        }
        int move = c->file_count - at - (c->file_count == FILES_MAX);
        memmove(c->files[at + 1], c->files[at], (size_t)move * sizeof *c->files);
        strcpy(c->files[at], entry.name);
        c->file_count += c->file_count < FILES_MAX;
    }
}

static void next_file(cal_t *c)
{
    if (c->file)
        os_close(c->file);
    c->file = NULL;
    c->file_at++;
    if (c->only_own || c->file_at >= c->file_count) {
        c->reading = IDLE;
        c->version++;
    }
}

static void read_step(cal_t *c)
{
    char path[PATH];
    if (!c->file) {
        if (c->file_at == 0 && !c->own_exists)
            return next_file(c);
        path_of(c, c->file_at, path);
        c->file = os_open(path, OS_READ);
        if (!c->file) {
            c->problem = os_error() == OS_NOT_FOUND ? c->problem : os_error();
            return next_file(c);
        }
        c->reader.found = found;
        c->reader.context = c;
        c->reader.summary = NULL;
        cal_read_start(&c->reader);
    }
    for (int i = 0; i < CHUNKS; i++) {
        size_t got = os_read(c->file, c->chunk, CHUNK);
        cal_read(&c->reader, c->chunk, got);
        c->done += (uint32_t)got;
        if (got && c->file_at == 0)
            c->own_last = c->chunk[got - 1];
        if (got == CHUNK)
            continue;
        bool error = os_error() != OS_OK;
        if (error)
            c->problem = os_error();
        cal_read_end(&c->reader);
        c->broken += c->reader.broken;
        if (c->file_at == 0) {
            /* Changes are written only on top of a reading of the whole file as it was listed. */
            c->own_whole = !error && c->reader.offset == c->own_size;
            c->own_broken = c->reader.broken;
            c->own_end = c->reader.end;
        }
        return next_file(c);
    }
}

/* The title of an event in full, from its file. Falls back to what memory has. */
static void read_title(cal_t *c, const cal_event_t *e)
{
    char path[PATH], bytes[256];
    cal_reader_t r;
    memset(&r, 0, sizeof r);
    snprintf(c->title, sizeof c->title, "%.*s", (int)e->title, title_of(c, e));
    if (e->size > BLOCK_MAX)
        return;
    path_of(c, e->file, path);
    os_file_t *file = os_open(path, OS_READ);
    if (!file)
        return;
    r.summary = c->title;
    cal_read_start(&r);
    if (os_seek(file, e->at))
        for (uint32_t left = e->size; left > 0;) {
            size_t got = os_read(file, bytes, left < sizeof bytes ? left : sizeof bytes);
            if (!got)
                break;
            cal_read(&r, bytes, got);
            left -= (uint32_t)got;
        }
    cal_read_end(&r);
    os_close(file);
}

/* --- Changing calendar.ics --- */

static bool put(void *context, const char *bytes, size_t size)
{
    return os_write(context, bytes, size);
}

/* An event read back from the block that a change or a deletion copies. Only the event that was
 * opened, whole and alone, lets the job go on. */
static void block_found(void *context, const cal_found_t *f)
{
    cal_t *c = context;
    const cal_event_t *e = &f->event, *o = &c->opened;
    bool same = !e->at && e->size == o->size && e->start == o->start && e->uid == o->uid &&
                e->replaces == o->replaces && cal_hash(f->title, e->title) == c->opened_title;
    c->job.found = same && !c->job.found ? 1 : 2;
}

static void when_lines(char *out, size_t room, size_t *n, int32_t day, int minute, int length)
{
    char value[40];
    int y, m, d, h = minute / 60, min = minute % 60;
    cal_date(day, &y, &m, &d);
    if (minute < 0) {
        snprintf(value, sizeof value, "%04d%02d%02d", y, m, d);
        *n += cal_line(out + *n, room - *n, "DTSTART;VALUE=DATE", value, false);
        cal_date(day + (length + DAY - 1) / DAY, &y, &m, &d);
        snprintf(value, sizeof value, "%04d%02d%02d", y, m, d);
        *n += cal_line(out + *n, room - *n, "DTEND;VALUE=DATE", value, false);
        return;
    }
    snprintf(value, sizeof value, "%04d%02d%02dT%02d%02d00", y, m, d, h, min);
    *n += cal_line(out + *n, room - *n, "DTSTART", value, false);
    if (length <= 0)
        return;
    int32_t end = day * DAY + minute + length;
    cal_date(day_of(end), &y, &m, &d);
    snprintf(value, sizeof value, "%04d%02d%02dT%02d%02d00", y, m, d, (int)(end % DAY / 60),
             (int)(end % 60));
    *n += cal_line(out + *n, room - *n, "DTEND", value, false);
}

static void rule_line(char *out, size_t room, size_t *n, int freq, int interval)
{
    static const char *const freqs[] = {"", "DAILY", "WEEKLY", "MONTHLY", "YEARLY"};
    char value[40];
    if (freq == ONCE)
        return;
    if (interval > 1)
        snprintf(value, sizeof value, "FREQ=%s;INTERVAL=%d", freqs[freq], interval);
    else
        snprintf(value, sizeof value, "FREQ=%s", freqs[freq]);
    *n += cal_line(out + *n, room - *n, "RRULE", value, false);
}

/* What changes, as the bits of cal_rewrite_t, or all of them for a new event. The days a
 * repeating event leaves out move with its time, or other programs would bring them back. */
static int changes(const cal_t *c)
{
    const cal_line_t *a = &c->parsed, *b = &c->original;
    if (!c->editing)
        return NEW_TITLE | NEW_TIME | NEW_RULE | NEW_COLOUR;
    bool time = a->day != b->day || a->minute != b->minute || a->length != b->length;
    return (strcmp(a->title, b->title) ? NEW_TITLE : 0) | (time ? NEW_TIME : 0) |
           (time && c->opened.exdates ? NEW_EXDATES : 0) |
           (a->freq != b->freq || a->interval != b->interval ? NEW_RULE : 0) |
           (c->colour != c->original_colour ? NEW_COLOUR : 0);
}

/* A repeating event with days moved apart by events of their own keeps its time: those events
 * name the old one, in other blocks of the file. So does one with more left out days than the
 * app keeps. */
static bool time_locked(const cal_t *c)
{
    const cal_event_t *e = &c->opened;
    return c->editing && changes(c) & NEW_TIME && e->freq != ONCE &&
           (e->flags & MOVED || e->exdates == EXDATES_MAX);
}

/* The left out days, moved as far as the first day, at the new time. */
static void exdate_line(const cal_t *c, char *out, size_t room, size_t *n)
{
    const cal_line_t *p = &c->parsed;
    const int32_t *days = exdates_of(c, &c->opened);
    char value[EXDATES_MAX * 17];
    size_t v = 0;
    for (int i = 0; i < c->opened.exdates; i++) {
        int y, m, d;
        cal_date(days[i] + p->day - first_day(&c->opened), &y, &m, &d);
        v += (size_t)snprintf(value + v, sizeof value - v, "%s%04d%02d%02d", i ? "," : "", y, m, d);
        if (p->minute >= 0)
            v += (size_t)snprintf(value + v, sizeof value - v, "T%02d%02d00", p->minute / 60,
                                  p->minute % 60);
    }
    *n +=
        cal_line(out + *n, room - *n, p->minute < 0 ? "EXDATE;VALUE=DATE" : "EXDATE", value, false);
}

static size_t event_lines(const cal_t *c, int replace, char *out, size_t room)
{
    const cal_line_t *p = &c->parsed;
    size_t n = 0;
    if (replace & NEW_TITLE)
        n += cal_line(out + n, room - n, "SUMMARY", p->title, true);
    if (replace & NEW_TIME)
        when_lines(out, room, &n, p->day, p->minute, p->length);
    if (replace & NEW_RULE)
        rule_line(out, room, &n, p->freq, p->interval);
    if (replace & NEW_EXDATES)
        exdate_line(c, out, room, &n);
    if (replace & NEW_COLOUR)
        n += cal_line(out + n, room - n, "COLOR", cal_colour_names[c->colour], false);
    return n;
}

/* A whole new event, with a file around it when there is none yet. `newline` ends the last line
 * of a file that was not ended. */
static size_t new_event(const cal_t *c, bool newline, char *out, size_t room)
{
    static const char head[] =
        "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//SumiOS//Calendar//EN\r\n";
    static const char tail[] = "END:VCALENDAR\r\n";
    char value[48];
    size_t n = 0;
    bool alone = !c->own_exists || !c->own_size;
    if (alone)
        n += (size_t)snprintf(out, room, "%s", head);
    else if (newline)
        n += (size_t)snprintf(out, room, "\r\n");
    n += (size_t)snprintf(out + n, room - n, "BEGIN:VEVENT\r\n");
    snprintf(value, sizeof value, "%08lx%08lx@sumios", (unsigned long)os_random(),
             (unsigned long)os_random());
    n += cal_line(out + n, room - n, "UID", value, false);
    if (c->clock) {
        int32_t utc = c->today * DAY + c->minute - c->zone;
        int y, m, d;
        cal_date(day_of(utc), &y, &m, &d);
        snprintf(value, sizeof value, "%04d%02d%02dT%02d%02d%02dZ", y, m, d, (int)(utc % DAY / 60),
                 (int)(utc % 60), c->second);
        n += cal_line(out + n, room - n, "DTSTAMP", value, false);
    }
    n += event_lines(c, NEW_TITLE | NEW_TIME | NEW_RULE | NEW_COLOUR, out + n, room - n);
    n += (size_t)snprintf(out + n, room - n, "END:VEVENT\r\n");
    if (alone)
        n += (size_t)snprintf(out + n, room - n, "%s", tail);
    return n < room ? n : 0;
}

/* Closes the files of a job. What it made goes only while the old file is there, or never was: a
 * removal of the old one that failed halfway may have left the new one as the only copy. */
static void close_job(cal_t *c)
{
    job_t *j = &c->job;
    char path[PATH];
    os_entry_t entry;
    if (j->from)
        os_close(j->from);
    if (j->to)
        os_close(j->to);
    j->from = j->to = NULL;
    path_of(c, 0, path);
    if (j->made && (!j->size || os_look(path, &entry)))
        os_remove(new_path);
    j->made = false;
}

/* calendar.ics is not what was read, though its size and time say it is. It is read again, and the
 * change is tried once more: as the reading is not whole, run_pending counts the try. */
static void again(cal_t *c)
{
    close_job(c);
    c->own_whole = false;
    c->pending = c->job.kind;
}

/* What the screen wants of the keyboard: letters, arrows, or both where a letter starts an
 * event. */
static void ask_letters(const cal_t *c)
{
    if (c->screen <= NEXT_VIEW)
        list_typing();
    else
        os_typing(c->screen == ADD && c->focus == TYPING);
}

static void end_job(cal_t *c, bool ok)
{
    job_t *j = &c->job;
    os_error_t error = os_error();
    close_job(c);
    c->saving = false;
    if (!ok) {
        c->failed = error == OS_OK ? OS_FAILED : error;
        c->asking = false;
        c->full = true;
        return;
    }
    c->failed = OS_OK;
    c->own_exists = true;
    c->asking = false;
    c->screen = c->view;
    c->selected = -1;
    if (j->kind != DELETE && c->parsed.day != NO_DAY)
        c->chosen = c->parsed.day;
    ask_letters(c);
    c->full = true;
    read_own_again(c);
}

static void start_job(cal_t *c, int kind)
{
    job_t *j = &c->job;
    memset(j, 0, offsetof(job_t, text));
    j->kind = (uint8_t)kind;
    c->saving = true;
    c->failed = OS_OK;
    if (kind == NEW) {
        j->cut = j->skip = c->own_end ? c->own_end : c->own_size;
        bool newline = !c->own_end && c->own_last != '\n';
        j->text_size = (uint16_t)new_event(c, newline, j->text, sizeof j->text);
    } else {
        j->cut = c->opened.at;
        j->skip = c->opened.at + c->opened.size;
        c->reader.found = block_found;
        c->reader.context = c;
        c->reader.summary = NULL;
        cal_read_start(&c->reader);
    }
    if (kind == CHANGE) {
        j->text_size = (uint16_t)event_lines(c, changes(c), j->text, sizeof j->text);
        j->rewrite = (cal_rewrite_t){.put = put,
                                     .lines = j->text,
                                     .lines_size = j->text_size,
                                     .replace = (uint8_t)changes(c)};
    }
    if (!os_make_folder(FOLDER) && os_error() != OS_EXISTS)
        return end_job(c, false);
    char path[PATH];
    path_of(c, 0, path);
    j->size = c->own_exists ? c->own_size : 0;
    if (j->size && !(j->from = os_open(path, OS_READ)))
        return end_job(c, false);
    /* A calendar.new without calendar.ics is the only copy, for repair() to put in its place. */
    os_entry_t entry;
    if (os_look(new_path, &entry) && !os_look(path, &entry))
        return end_job(c, false);
    if (!(j->to = os_open(new_path, OS_WRITE)))
        return end_job(c, false);
    j->made = true;
    j->rewrite.context = j->to;
    j->phase = j->from ? HEAD : INSERT;
}

/* Also when the removal says it failed but the file is gone all the same. */
static bool gone(const char *path)
{
    os_entry_t entry;
    return os_remove(path) || os_error() == OS_NOT_FOUND ||
           (!os_look(path, &entry) && os_error() == OS_NOT_FOUND);
}

static bool starts_with(const char *bytes, size_t size, const char *word)
{
    size_t n = strlen(word);
    for (size_t i = 0; i < n; i++)
        if (i == size || (bytes[i] >= 'a' && bytes[i] <= 'z' ? bytes[i] - 32 : bytes[i]) != word[i])
            return false;
    return true;
}

static bool copy(cal_t *c, uint32_t up_to)
{
    job_t *j = &c->job;
    uint32_t n = up_to - j->at < CHUNK ? up_to - j->at : CHUNK;
    if (os_read(j->from, c->chunk, n) != n)
        return false;
    j->at += n;
    if (j->phase == BLOCK)
        cal_read(&c->reader, c->chunk, n);
    if (j->phase == BLOCK && j->kind == DELETE)
        return true;
    if (j->phase == BLOCK) {
        cal_rewrite(&j->rewrite, c->chunk, n);
        return !j->rewrite.failed;
    }
    return os_write(j->to, c->chunk, n);
}

/* Copies calendar.ics to calendar.new with the change, then puts it in the place of the old one.
 * Until then the old file is whole, and open() repairs a swap that was cut short. */
static void job_step(cal_t *c)
{
    job_t *j = &c->job;
    for (int i = 0; i < CHUNKS && c->saving; i++) {
        bool ok = true;
        switch (j->phase) {
        case HEAD:
            if (j->at < j->cut)
                ok = copy(c, j->cut);
            else
                j->phase = j->kind == NEW ? INSERT : BLOCK;
            break;
        case BLOCK:
            if (j->at < j->skip) {
                ok = copy(c, j->skip);
            } else {
                /* The block must still be the event that was opened. */
                cal_read_end(&c->reader);
                if (j->found != 1)
                    return again(c);
                ok = j->kind != CHANGE || cal_rewrite_end(&j->rewrite);
                j->phase = TAIL;
            }
            break;
        case INSERT:
            ok = j->text_size && os_write(j->to, j->text, j->text_size);
            j->phase = j->from ? TAIL : SWAP;
            break;
        case TAIL: {
            /* A new event goes in front of END:VCALENDAR, which must still be where it was. */
            bool end = j->kind == NEW && j->at == j->cut && j->cut < j->size;
            size_t got = os_read(j->from, c->chunk, CHUNK);
            j->at += (uint32_t)got;
            if (end && !starts_with(c->chunk, got, "END:VCALENDAR"))
                return again(c);
            ok = (got == CHUNK || os_error() == OS_OK) && (!got || os_write(j->to, c->chunk, got));
            if (got < CHUNK)
                j->phase = SWAP;
            break;
        }
        case SWAP: {
            static const cal_steps_t steps = {gone, os_rename};
            char path[PATH];
            path_of(c, 0, path);
            if (j->from)
                os_close(j->from);
            j->from = NULL;
            ok = os_close(j->to);
            j->to = NULL;
            /* Every byte of the old file went into the new one, or the old one stays. */
            int whole = ok && j->at == j->size ? cal_swap(&steps, new_path, path) : OLD_KEPT;
            j->made &= whole == OLD_KEPT;
            end_job(c, whole != OLD_KEPT);
            /* The change is in calendar.new, which the next listing puts in place. Saying it
             * failed would only make a second Enter add it twice. */
            if (whole == NEW_KEPT)
                start_reading(c, c->centre);
            return;
        }
        }
        if (!ok)
            return end_job(c, false);
    }
}

/* --- The card on the home screen --- */

/* What waits in the system for one occurrence of an event, saved as "reminders". */
typedef struct {
    uint32_t at; /* Seconds since 1970 in UTC. */
    uint16_t tag;
    uint16_t zero;
} reminder_t;
enum { REMINDERS = 8, BEFORE = 10 /* Minutes. */ };

/* One of its own for each event and day, that stays the same while neither changes. */
static uint16_t tag_of(const seen_t *seen, const cal_event_t *e, const reminder_t *others, int n)
{
    uint32_t both[] = {e->uid, (uint32_t)seen->start};
    uint32_t hash = cal_hash((const char *)both, sizeof both);
    uint16_t tag = (uint16_t)(hash ^ hash >> 16);
    for (int i = 0; i < n; i++)
        if (!tag || others[i].tag == tag) {
            tag++;
            i = -1;
        }
    return tag ? tag : 1;
}

/* A reminder before each of the next events with a time. One that waits already is left alone. */
static void post_reminders(const cal_t *c)
{
    reminder_t was[REMINDERS] = {0}, next[REMINDERS] = {0};
    int32_t now = c->today * DAY + c->minute;
    int n = 0;
    const seen_t *of[REMINDERS];
    size_t had = os_load("reminders", was, sizeof was) / sizeof *was;
    had = had < REMINDERS ? had : REMINDERS;
    for (int i = 0; i < c->seen_count && n < REMINDERS; i++) {
        const cal_event_t *e = &c->events[c->seen[i].event];
        if (e->flags & ALL_DAY || c->seen[i].start - BEFORE <= now)
            continue;
        next[n].tag = tag_of(&c->seen[i], e, next, n);
        next[n].at = (uint32_t)((int64_t)cal_to_utc(c->seen[i].start - BEFORE) * 60);
        of[n++] = &c->seen[i];
    }
    /* First what is no longer true, which makes room. What has come stays in the list. */
    uint32_t utc = (uint32_t)((int64_t)cal_to_utc(now) * 60);
    for (size_t k = 0; k < had; k++) {
        bool still = was[k].at <= utc;
        for (int i = 0; i < n; i++)
            still |= next[i].tag == was[k].tag;
        if (!still)
            os_notify_cancel(was[k].tag);
    }
    int kept = 0;
    for (int i = 0; i < n; i++) {
        char title[TITLE_KEEP + 1], time[16], line[48];
        const cal_event_t *e = &c->events[of[i]->event];
        snprintf(title, sizeof title, "%.*s", (int)e->title, title_of(c, e));
        clock_text(of[i]->start % DAY, time, sizeof time);
        text_starts_at(os_language(), line, sizeof line, time);
        if (os_notify(&(os_notice_t){.title = title, .line = line, .at = next[i].at, .tag = next[i].tag}))
            next[kept++] = next[i];
    }
    os_save("reminders", next, (size_t)kept * sizeof *next);
}

/* The next event as the card on the home screen, and the reminders. Worked out again from the
 * events each time, so nothing depends on a card set earlier. */
static void remind(cal_t *c)
{
    char title[TITLE_KEEP + 1], day[32], time[16], line[64];
    if (!c->clock) {
        os_card(NULL);
        return;
    }
    /* Far from today memory does not know what comes next, and the card stays as it is. */
    if (c->reading != IDLE || c->today < c->low || c->today > c->high)
        return;
    upcoming(c);
    if (!c->problem) /* Without the card or a file nothing says that an event is gone. */
        post_reminders(c);
    if (!c->seen_count) {
        os_card(NULL);
        return;
    }
    const cal_event_t *e = &c->events[c->seen[0].event];
    int32_t start = c->seen[0].start, now = c->today * DAY + c->minute;
    int64_t base = c->last_now - (int64_t)c->second * SECOND;
    snprintf(title, sizeof title, "%.*s", (int)e->title, title_of(c, e));
    short_date(c, day_of(start), day, sizeof day);
    if (e->flags & ALL_DAY)
        snprintf(time, sizeof time, "%s", say(TEXT_ALL_DAY));
    else
        clock_text(start % DAY, time, sizeof time);
    text_day_time(os_language(), line, sizeof line, day, time);
    os_card_t card = {title, line, NULL, ink(palette[e->colour]).value, c->last_now, 0, NULL};
    int32_t end = e->flags & ALL_DAY && start > now ? start : start + e->length;
    card.end = base + (int64_t)(end - now) * 60 * SECOND;
    if (card.end <= card.start)
        card.end = card.start + SECOND;
    os_card(&card);
}

/* --- The line --- */

static void parse(cal_t *c)
{
    cal_parse(c->line, c->clock ? c->today : NO_DAY, c->minute, &c->parsed);
    /* While the line says the length it said at first, the event keeps its own, which a line may
     * not be able to say: several days, more than a day, or none. */
    if (c->editing && c->parsed.length == c->said_length &&
        c->parsed.says_length == c->original.says_length &&
        (c->parsed.minute < 0) == (c->original.minute < 0))
        c->parsed.length = c->opened.length;
}

/* How a day is written in the line, in the language of the device. */
static size_t day_words(const cal_t *c, int32_t day, char *out, size_t size)
{
    int y, m, d;
    cal_date(day, &y, &m, &d);
    if (c->clock && day == c->today)
        return (size_t)snprintf(out, size, "%s ", say(TEXT_TODAY));
    if (c->clock && day == c->today + 1)
        return (size_t)snprintf(out, size, "%s ", say(TEXT_TOMORROW));
    if (c->clock && day > c->today && day < c->today + 300) {
        char date[32];
        text_day_month(os_language(), date, sizeof date, d, say((text_t)(TEXT_OF_MONTH_1 + m - 1)));
        return (size_t)snprintf(out, size, "%s ", date);
    }
    return (size_t)snprintf(out, size, "%d.%02d.%d ", d, m, y);
}

static void start_line(cal_t *c, const char *start)
{
    snprintf(c->line, sizeof c->line, "%s", start);
    c->screen = ADD;
    c->focus = TYPING;
    c->colour = 0;
    c->editing = false;
    c->failed = OS_OK;
    c->full = true;
    ask_letters(c);
    parse(c);
}

static void add_on(cal_t *c, int32_t day)
{
    char words[48];
    day_words(c, day, words, sizeof words);
    start_line(c, words);
}

/* The line that says what the event on the details screen is, to be changed. */
static void start_change(cal_t *c)
{
    const cal_event_t *e = &c->opened;
    char line[TYPED_MAX + 1], part[48];
    int y, m, d, n;
    cal_date(first_day(e), &y, &m, &d);
    n = snprintf(line, sizeof line, "%d.%02d.%d ", d, m, y);
    if (!(e->flags & ALL_DAY)) {
        clock_text(e->start % DAY, part, sizeof part);
        n += snprintf(line + n, sizeof line - (size_t)n, "%s", part);
        if (e->length != 60 && e->length > 0 && e->length < DAY) {
            clock_text((e->start + e->length) % DAY, part, sizeof part);
            n += snprintf(line + n, sizeof line - (size_t)n, "-%s", part);
        }
        n += snprintf(line + n, sizeof line - (size_t)n, " ");
    }
    if (!(e->flags & ODD_RULE) && e->freq != ONCE) {
        repeat_text(e->freq, e->interval, part, sizeof part);
        n += snprintf(line + n, sizeof line - (size_t)n, "%s ", part);
    }
    snprintf(line + n, sizeof line - (size_t)n, "%s", c->title);
    start_line(c, line);
    c->editing = true;
    c->colour = c->original_colour = e->colour;
    c->said_length = c->parsed.length;
    c->parsed.length = e->length;
    c->original = c->parsed;
    snprintf(c->original_line, sizeof c->original_line, "%s", c->line);
}

/* The event being changed or deleted, in what was read last: the same UID, title and start, and
 * the same occurrence, as one of a series can have an event of its own. Where it is in the file
 * comes from that reading. Of several, only the one in the same place will do. */
static bool refind(cal_t *c)
{
    const cal_event_t *one = NULL;
    for (int i = 0; i < c->count; i++) {
        const cal_event_t *e = &c->events[i];
        if (e->file != 0 || e->start != c->opened.start || e->uid != c->opened.uid ||
            e->replaces != c->opened.replaces ||
            cal_hash(title_of(c, e), e->title) != c->opened_title)
            continue;
        if (e->at == c->opened.at && e->size == c->opened.size) {
            c->opened = *e;
            return true;
        }
        if (one)
            return false;
        one = e;
    }
    if (one)
        c->opened = *one;
    return one;
}

/* Whether calendar.ics on the card is the one read last, whole, or is known not to be there. */
static bool own_current(const cal_t *c)
{
    char path[PATH];
    os_entry_t entry;
    path_of(c, 0, path);
    if (os_look(path, &entry))
        return c->own_exists && c->own_whole && !entry.folder && entry.size == c->own_size &&
               entry.changed == c->own_changed;
    return os_error() == OS_NOT_FOUND && !c->own_exists && c->listed_whole;
}

static void refuse(cal_t *c, os_error_t why)
{
    c->saving = false;
    c->pending = NO_JOB;
    c->asking = false;
    c->failed = why ? why : OS_FAILED;
    c->full = c->top_changed = true;
}

/* A change is written only on top of a whole reading of the file that is on the card now. If
 * that is not what memory holds, the files are read once more and it is decided again. */
static void run_pending(cal_t *c)
{
    int kind = c->pending;
    c->pending = NO_JOB;
    if (own_current(c) && (kind == NEW || refind(c)))
        return kind == CHANGE && time_locked(c) ? refuse(c, OS_FAILED) : start_job(c, kind);
    if (c->tries++)
        return refuse(c, own_current(c) ? OS_NOT_FOUND : c->problem);
    c->pending = (uint8_t)kind;
    int32_t day = kind != NEW               ? day_of(c->opened_start)
                  : c->parsed.day != NO_DAY ? c->parsed.day
                                            : c->chosen;
    start_reading(c, day);
}

static void request(cal_t *c, int kind)
{
    c->saving = true;
    c->failed = OS_OK;
    c->tries = 0;
    c->pending = (uint8_t)kind;
    if (c->reading == IDLE)
        run_pending(c);
}

static bool can_save(const cal_t *c)
{
    return c->parsed.title[0] && !c->parsed.needs_clock && !c->saving && !time_locked(c);
}

static void save(cal_t *c)
{
    if (!can_save(c))
        return;
    if (c->editing && !changes(c)) {
        c->screen = c->view;
        c->full = true;
        return;
    }
    request(c, c->editing ? CHANGE : NEW);
}

/* Shown until the next key, and again after the files are read again or the app opens. */
static int notice(const cal_t *c)
{
    if (c->notice_away)
        return QUIET;
    if (c->problem == OS_NO_CARD)
        return NOTICE_NO_CARD;
    if (c->problem)
        return NOTICE_UNREADABLE;
    if (!c->clock)
        return NO_CLOCK;
    if (c->broken)
        return BROKEN;
    if (c->lost)
        return CROWDED;
    return c->too_many_files ? FILES : QUIET;
}

/* --- Keys --- */

static void open_details(cal_t *c, const seen_t *seen)
{
    c->opened = c->events[seen->event];
    c->opened_start = seen->start;
    c->opened_title = cal_hash(title_of(c, &c->opened), c->opened.title);
    read_title(c, &c->opened);
    c->screen = DETAILS;
    c->asking = false;
    c->failed = OS_OK;
    c->full = true;
}

/* Where the three days open: at the time now, or at the first event. */
static void settle_days(cal_t *c)
{
    int hour = 8;
    collect(c, c->chosen, c->chosen + 2, INT32_MIN);
    for (int i = c->seen_count - 1; i >= 0; i--)
        if (!(c->events[c->seen[i].event].flags & ALL_DAY) && day_of(c->seen[i].start) >= c->chosen)
            hour = c->seen[i].start % DAY / 60;
    if (c->clock && c->today >= c->chosen && c->today <= c->chosen + 2)
        hour = c->minute / 60;
    c->scroll = (int16_t)(hour < 21 ? hour : 21);
    c->selected = -1;
}

static void choose(cal_t *c, int32_t day)
{
    c->chosen = day;
    c->selected = -1;
    c->first_row = 0;
    if (c->screen == DAYS_VIEW)
        settle_days(c);
}

static void month_key(cal_t *c, int code)
{
    static const int moves[] = {-7, 7, -1, 1};
    if (code >= OS_KEY_UP && code <= OS_KEY_RIGHT)
        choose(c, c->chosen + moves[code - OS_KEY_UP]);
    if (code != OS_KEY_ENTER)
        return;
    collect(c, c->chosen, c->chosen, INT32_MIN);
    if (!c->seen_count)
        return add_on(c, c->chosen);
    c->screen = c->view = DAYS_VIEW;
    c->from_month = true;
    settle_days(c);
}

static void days_key(cal_t *c, int code)
{
    collect(c, c->chosen, c->chosen + 2, INT32_MIN);
    if (code == OS_KEY_LEFT || code == OS_KEY_RIGHT)
        choose(c, c->chosen + (code == OS_KEY_LEFT ? -1 : 1));
    if (code == OS_KEY_UP || code == OS_KEY_DOWN) {
        int way = code == OS_KEY_UP ? -1 : 1;
        if (!c->seen_count) {
            int scroll = c->scroll + way;
            c->scroll = (int16_t)(scroll < 0 ? 0 : scroll > 21 ? 21 : scroll);
        } else {
            int selected = c->selected + way;
            c->selected = (int16_t)(selected < -1               ? -1
                                    : selected >= c->seen_count ? c->seen_count - 1
                                                                : selected);
        }
        if (c->selected >= 0 && !(c->events[c->seen[c->selected].event].flags & ALL_DAY)) {
            int hour = c->seen[c->selected].start % DAY / 60;
            if (day_of(c->seen[c->selected].start) < c->chosen)
                hour = 0;
            if (hour < c->scroll || hour > c->scroll + 2)
                c->scroll = (int16_t)(hour < 21 ? hour : 21);
        }
    }
    if (code == OS_KEY_ENTER) {
        if (c->selected >= 0)
            open_details(c, &c->seen[c->selected]);
        else
            add_on(c, c->chosen);
    }
}

static void next_key(cal_t *c, int code)
{
    upcoming(c);
    if (code == OS_KEY_UP && c->selected > 0)
        c->selected--;
    if (code == OS_KEY_DOWN && c->selected + 1 < c->seen_count)
        c->selected++;
    if (code == OS_KEY_ENTER) {
        if (c->seen_count)
            open_details(c, &c->seen[c->selected]);
        else if (c->clock)
            add_on(c, c->today);
    }
}

static bool starts_event(const os_key_t *key)
{
    unsigned code = key->code;
    return !(key->held & (OS_CTRL | OS_OPT)) && code < OS_KEY_UP &&
           ((code >= '0' && code <= '9') || ((code | 32) >= 'a' && (code | 32) <= 'z') ||
            code >= 0xC0);
}

static bool view_key(cal_t *c, const os_key_t *key)
{
    char typed[3];
    int code = key->code;
    size_t size = os_key_text(key, typed);
    if ((code == OS_KEY_ESC || code == OS_KEY_ENTER) && key->kind != OS_PRESS)
        return true;
    if (code == OS_KEY_ESC) {
        if (!c->from_month || c->screen != DAYS_VIEW)
            return false;
        c->screen = c->view = MONTH_VIEW;
        c->from_month = false;
    } else if (code == OS_KEY_TAB && key->kind == OS_PRESS) {
        c->screen = c->view = (uint8_t)((c->view + 1) % 3);
        c->from_month = false;
        choose(c, c->chosen);
    } else if (code == ' ' && key->kind == OS_PRESS) {
        if (c->clock)
            choose(c, c->today);
    } else if (size && starts_event(key) && key->kind == OS_PRESS) {
        typed[size] = 0;
        start_line(c, typed);
        return true;
    } else if (c->screen == MONTH_VIEW) {
        month_key(c, code);
    } else if (c->screen == DAYS_VIEW) {
        days_key(c, code);
    } else {
        next_key(c, code);
    }
    c->full |= c->screen != MONTH_VIEW;
    return true;
}

/* Every key here acts once, however long it is held. */
static void details_key(cal_t *c, const os_key_t *key)
{
    int code = key->code;
    bool own = c->opened.file == 0 && !c->saving;
    if (key->kind != OS_PRESS)
        return;
    c->full = true;
    if (code == OS_KEY_ESC) {
        if (c->asking)
            c->asking = false;
        else
            c->screen = c->view;
        c->failed = OS_OK;
    } else if (code == OS_KEY_BACKSPACE && own) {
        c->asking = true;
        c->yes = false;
    } else if ((code == OS_KEY_LEFT || code == OS_KEY_RIGHT) && own && c->asking) {
        c->yes = code == OS_KEY_RIGHT;
    } else if (code == OS_KEY_ENTER && own && c->asking) {
        if (c->yes)
            request(c, DELETE);
        else
            c->asking = false;
    } else if (code == OS_KEY_ENTER && own) {
        start_change(c);
    }
}

static void back_one(char *line)
{
    size_t n = strlen(line);
    while (n > 0 && ((uint8_t)line[n - 1] & 0xC0) == 0x80)
        n--;
    line[n > 0 ? n - 1 : 0] = 0;
}

static void add_key(cal_t *c, const os_key_t *key)
{
    char typed[3];
    int code = key->code;
    size_t size = os_key_text(key, typed), n = strlen(c->line);
    if (c->saving || ((code == OS_KEY_ESC || code == OS_KEY_ENTER) && key->kind != OS_PRESS))
        return;
    c->failed = OS_OK;
    c->top_changed = true;
    if (code == OS_KEY_ESC) {
        c->screen = c->editing && !c->check_edit ? DETAILS : c->view;
        c->full = true;
        return;
    }
    if (code == OS_KEY_ENTER)
        return save(c);
    if (code == OS_KEY_TAB && key->kind == OS_PRESS) {
        c->focus = (uint8_t)((c->focus + 1) % 3);
        c->full = true;
    } else if (c->focus == COLOURS_ROW && (code == OS_KEY_LEFT || code == OS_KEY_RIGHT)) {
        c->colour = (uint8_t)((c->colour + (code == OS_KEY_LEFT ? COLOURS - 1 : 1)) % COLOURS);
        c->full = true;
    } else if (c->focus != TYPING) {
        return;
    } else if (code == OS_KEY_BACKSPACE) {
        back_one(c->line);
    } else if (size && code != OS_KEY_TAB && n + size < sizeof c->line) {
        memcpy(c->line + n, typed, size);
        c->line[n + size] = 0;
    }
    parse(c);
}

/* --- The clock --- */

static void tick(cal_t *c, int64_t now)
{
    os_time_t t;
    c->last_now = now;
    c->clock = os_time(&t);
    if (!c->clock)
        return;
    c->today = cal_day(t.year, t.month, t.day);
    c->minute = (int16_t)(t.hour * 60 + t.minute);
    c->second = (int8_t)t.second;
    c->zone = t.zone;
}

static int64_t next_minute(const cal_t *c, int64_t now)
{
    return c->clock ? now + (60 - c->second) * (int64_t)SECOND : OS_NEVER;
}

static int64_t next_day(const cal_t *c, int64_t now)
{
    return c->clock ? now + ((int64_t)(DAY - c->minute) * 60 - c->second) * SECOND : OS_NEVER;
}

/* --- Opening and closing --- */

static void open(void *app, int64_t now)
{
    cal_t *c = app;
    place_t place = {0};
    tick(c, now);
    size_t size = os_load("place", &place, sizeof place);
    if (size != sizeof place || place.version != PLACE_VERSION || place.view > NEXT_VIEW ||
        (place.screen != ADD && place.screen != place.view) || place.colour >= COLOURS ||
        place.original_colour >= COLOURS || !memchr(place.line, 0, sizeof place.line) ||
        !memchr(place.original, 0, sizeof place.original) || place.chosen < 0 ||
        place.chosen > cal_day(4000, 1, 1))
        memset(&place, 0, sizeof place);
    c->view = c->screen = place.view;
    ask_letters(c);
    c->chosen = place.version ? place.chosen : cal_day(2026, 1, 1);
    if (c->clock && (!place.version || place.today != c->today))
        c->chosen = c->today;
    c->selected = -1;
    /* Around the event being changed, so that it is found however far away it is. */
    bool editing = place.screen == ADD && place.editing;
    start_reading(c, editing ? day_of(place.start) : c->chosen);
    if (place.screen == ADD) {
        start_line(c, place.line);
        c->colour = place.colour;
        if (editing) {
            /* Whether the event is still there is known once the files are read. */
            c->editing = c->check_edit = true;
            c->opened = (cal_event_t){.start = place.start,
                                      .length = place.length,
                                      .at = place.at,
                                      .size = place.size,
                                      .uid = place.uid,
                                      .replaces = place.replaces};
            c->opened_title = place.title;
            c->original_colour = place.original_colour;
            snprintf(c->original_line, sizeof c->original_line, "%s", place.original);
            cal_parse(c->original_line, c->clock ? c->today : NO_DAY, c->minute, &c->original);
            c->said_length = c->original.length;
            c->original.length = place.length;
            parse(c);
        }
    }
    if (c->screen == DAYS_VIEW)
        settle_days(c);
    c->full = true;
}

/* A change that is not finished is dropped, and the old file stays whole. */
static void drop_job(cal_t *c)
{
    close_job(c);
    c->saving = false;
    c->pending = NO_JOB;
}

/* What is left of a change or of reading calendar.ics again is done here, when it is little.
 * Otherwise the line is kept to be saved next time, and the card on the home screen stays. */
static void close(void *app)
{
    cal_t *c = app;
    place_t place = {.version = PLACE_VERSION,
                     .view = c->view,
                     .colour = c->colour,
                     .original_colour = c->original_colour,
                     .editing = c->editing,
                     .chosen = c->chosen,
                     .today = c->today,
                     .at = c->opened.at,
                     .size = c->opened.size,
                     .uid = c->opened.uid,
                     .title = c->opened_title,
                     .start = c->opened.start,
                     .length = c->opened.length,
                     .replaces = c->opened.replaces};
    const job_t *j = &c->job;
    if (c->saving && !c->pending && j->from && j->at + CLOSE_MAX < j->size)
        drop_job(c);
    for (int i = 0; i < 100000 && c->saving && !c->pending; i++)
        job_step(c);
    uint32_t read = c->file ? c->reader.offset : 0;
    if (c->reading == READING && c->only_own && read + CLOSE_MAX >= c->own_size)
        for (int i = 0; i < 100000 && c->reading == READING; i++)
            read_step(c);
    bool loaded = c->reading == IDLE && !c->saving;
    place.screen = c->screen == ADD ? ADD : c->view;
    if (c->screen == ADD) {
        snprintf(place.line, sizeof place.line, "%s", c->line);
        snprintf(place.original, sizeof place.original, "%s", c->original_line);
    }
    os_save("place", &place, sizeof place);
    stop_reading(c);
    if (c->saving)
        drop_job(c);
    if (loaded)
        remind(c);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    cal_t *c = app;
    if (key->kind == OS_RELEASE)
        return true;
    tick(c, now);
    if (c->screen <= NEXT_VIEW && notice(c) != QUIET && key->kind == OS_PRESS) {
        c->notice_away = true;
        c->full = true;
    }
    os_key_t meant = list_key_of(key);
    bool used = true;
    if (c->screen == ADD)
        add_key(c, key);
    else if (c->screen == DETAILS)
        details_key(c, key);
    else
        used = view_key(c, &meant);
    ask_letters(c);
    return used;
}

/* --- Drawing --- */

enum { MONTH_TOP = 35, NOTICE_TOP = 113 };

static void strip(const cal_t *c, gfx_surface_t *s)
{
    char line[96];
    const char *l = os_language();
    switch (notice(c)) {
    case QUIET:
        return;
    case NOTICE_NO_CARD:
        snprintf(line, sizeof line, "%s", say(TEXT_NO_CARD));
        break;
    case NOTICE_UNREADABLE:
        snprintf(line, sizeof line, "%s", say(TEXT_UNREADABLE));
        break;
    case NO_CLOCK:
        snprintf(line, sizeof line, "%s", say(TEXT_SET_THE_TIME));
        break;
    case BROKEN:
        text_broken(l, line, sizeof line, (int)c->broken);
        break;
    case CROWDED:
        snprintf(line, sizeof line, "%s", say(TEXT_TOO_MANY));
        break;
    default:
        text_too_many_files(l, line, sizeof line, FILES_MAX);
    }
    gfx_rect(s, 0, NOTICE_TOP, GFX_W, GFX_ROWS - NOTICE_TOP, ink(white));
    gfx_rect(s, 0, NOTICE_TOP, GFX_W, 1, ink(line_grey));
    text(s, 12, 129, line, OS_FONT_12_BOLD, red, GFX_LEFT, GFX_W - 24);
}

/* The right end of the first line: what the view is, or how far reading has come. `otherwise` may
 * be `out` itself, which snprintf must not be given as both: glibc empties `out` first. */
static void corner(const cal_t *c, char *out, size_t size, const char *otherwise)
{
    if (c->reading != IDLE && c->total > 64 * 1024)
        text_reading(os_language(), out, size, (int)((uint64_t)c->done * 100 / c->total));
    else if (otherwise != out)
        snprintf(out, size, "%s", otherwise);
}

static void draw_corner(const cal_t *c, gfx_surface_t *s)
{
    char label[48], widest[48];
    corner(c, label, sizeof label, "");
    text_reading(os_language(), widest, sizeof widest, 100);
    int left = 226 - width_of(widest, OS_FONT_12);
    gfx_rect(s, left, 0, GFX_W - left, c->screen == MONTH_VIEW ? 21 : 24, ink(white));
    text(s, c->screen == MONTH_VIEW ? 230 : 228, c->screen == MONTH_VIEW ? 17 : 20, label,
         OS_FONT_12, grey, GFX_RIGHT, 90);
}

static void mark(marks_t *m, int cell, int colour, int32_t start)
{
    int n = m->count[cell], at = n < 3 ? n : 3;
    while (at > 0 && m->start[cell][at - 1] > start)
        at--;
    if (at == 3)
        return;
    for (int k = (n < 3 ? n : 2); k > at; k--) {
        m->colour[cell][k] = m->colour[cell][k - 1];
        m->start[cell][k] = m->start[cell][k - 1];
    }
    m->colour[cell][at] = (uint8_t)colour;
    m->start[cell][at] = start;
    m->count[cell] += n < 3;
}

/* Worked out only when the month or the events change. While files are read, the marks of the
 * last month drawn with all of them stay, and a month not seen yet has none until reading ends. */
static void month_marks(cal_t *c, int32_t grid, int cells)
{
    marks_t *m = &c->marks;
    if (m->grid == grid && m->version == c->version)
        return;
    memset(m->count, 0, sizeof m->count);
    m->grid = grid;
    m->version = c->reading == IDLE ? c->version : UINT32_MAX;
    if (c->reading != IDLE)
        return;
    for (int i = 0; i < c->count; i++) {
        const cal_event_t *e = &c->events[i];
        int32_t start, from = grid - days_long(e);
        for (int k = 0; k < 64 && next_of(c, e, from, &start); k++) {
            if (day_of(start) >= grid + cells)
                break;
            for (int32_t d = day_of(start); d < grid + cells && covers(e, start, d); d++)
                if (d >= grid)
                    mark(m, (int)(d - grid), e->colour, start);
            from = day_of(start) + 1;
        }
    }
}

typedef struct {
    int32_t grid;
    int rows, row_height, month;
} month_t;

static void month_layout(const cal_t *c, month_t *g)
{
    int y, m, d;
    cal_date(c->chosen, &y, &m, &d);
    int32_t first = cal_day(y, m, 1);
    int before = cal_weekday(first), rows = (before + cal_month_days(y, m) + 6) / 7;
    g->grid = first - before;
    g->rows = rows < 5 ? 5 : rows;
    int bottom = notice(c) == QUIET ? GFX_ROWS : NOTICE_TOP;
    g->row_height = (bottom - MONTH_TOP) / g->rows;
    g->month = m;
}

static void draw_cell(const cal_t *c, gfx_surface_t *s, const month_t *g, const marks_t *m,
                      int cell)
{
    int col = cell % 7, row = cell / 7, x0 = 1 + 34 * col, top = MONTH_TOP + g->row_height * row;
    int32_t day = g->grid + cell;
    int y, mo, d;
    bool compact = g->row_height < 16, six = g->rows == 6;
    bool today = c->clock && day == c->today, chosen = day == c->chosen;
    char number[4];
    cal_date(day, &y, &mo, &d);
    snprintf(number, sizeof number, "%d", d);
    gfx_rect(s, x0 + 1, top + 1, 33, g->row_height - 1, ink(white));
    int baseline = top + (compact ? (g->row_height + 7) / 2 : six ? 11 : 13), x = x0 + 17;
    if (chosen) {
        if (compact)
            round_rect(s, x - 10, top + 1, 20, g->row_height - 2, 5, today ? blue : black);
        else
            circle(s, (float)x, baseline - 4.3f, six ? 6.8f : 7.6f, today ? blue : black);
        text(s, x, baseline, number, OS_FONT_12_BOLD, white, GFX_CENTER, 34);
    } else {
        uint32_t colour = today ? blue : mo != g->month ? outside : black;
        text(s, x, baseline, number, today ? OS_FONT_12_BOLD : OS_FONT_12, colour, GFX_CENTER, 34);
    }
    int n = m->count[cell];
    float bar_y = six ? top + 13.5f : chosen ? top + 17.0f : top + 16.0f;
    if (compact)
        bar_y = top + g->row_height - 2;
    float bar_h = compact || six ? 2.0f : chosen ? 2.6f : 3.0f;
    for (int k = 0; k < n; k++) {
        float w = n == 1 ? 28 : n == 2 ? 14 : 8, left = n == 2 ? 3 + k * 15.0f : 3 + k * 10.0f;
        round_rect(s, (float)x0 + left, bar_y, w, bar_h, 1, palette[m->colour[cell][k]]);
    }
}

static void draw_month(cal_t *c, gfx_surface_t *s)
{
    month_t g;
    char label[48];
    month_layout(c, &g);
    int cells = g.rows * 7;
    bool full = c->full || g.grid != c->shown_grid || c->version != c->shown_version ||
                c->today != c->shown_today;
    if (!full && c->chosen == c->shown_chosen)
        return;
    month_marks(c, g.grid, cells);
    const marks_t *m = &c->marks;
    if (!full) {
        for (int cell = 0; cell < cells; cell++)
            if (g.grid + cell == c->chosen || g.grid + cell == c->shown_chosen)
                draw_cell(c, s, &g, m, cell);
        strip(c, s);
        c->shown_chosen = c->chosen;
        return;
    }
    int y, mo, d;
    cal_date(c->chosen, &y, &mo, &d);
    gfx_clear(s, ink(white).value);
    const char *name = say((text_t)(TEXT_MONTH_1 + mo - 1));
    int w = text(s, 10, 17, name, OS_FONT_15_BOLD, black, GFX_LEFT, 150);
    snprintf(label, sizeof label, "%d", y);
    text(s, 10 + w + 6, 17, label, OS_FONT_15, grey, GFX_LEFT, 60);
    corner(c, label, sizeof label, say(TEXT_MONTH_VIEW));
    text(s, 230, 17, label, OS_FONT_12, grey, GFX_RIGHT, 80);
    bool today_shown = c->clock && c->today >= g.grid && c->today < g.grid + cells;
    for (int i = 0; i < 7; i++) {
        bool now = today_shown && cal_weekday(c->today) == i;
        text(s, 1 + 34 * i + 17, 31, say((text_t)(TEXT_WEEKDAY_1 + i)), OS_FONT_12,
             now ? blue : grey, GFX_CENTER, 34);
    }
    for (int r = 0; r < g.rows; r++)
        gfx_rect(s, 0, MONTH_TOP + g.row_height * r, GFX_W, 1, ink(line_grey));
    for (int i = 1; i < 7; i++)
        gfx_rect(s, 1 + 34 * i, MONTH_TOP, 1, GFX_ROWS - MONTH_TOP, ink(line_grey));
    for (int cell = 0; cell < cells; cell++)
        draw_cell(c, s, &g, m, cell);
    strip(c, s);
    c->shown_grid = g.grid;
    c->shown_chosen = c->chosen;
    c->shown_today = c->today;
    c->shown_version = c->version;
}

/* --- Three days --- */

enum { GX = 36, CW = 68, HOUR = 27 };

static void ring(gfx_surface_t *s, float x, float y, float w, float h)
{
    round_rect(s, x - 3, y - 3, w + 6, h + 6, 8.5f, black);
    round_rect(s, x - 1, y - 1, w + 2, h + 2, 7, white);
}

static void draw_box(const cal_t *c, gfx_surface_t *s, int index, float x, float y, float w,
                     float h, bool time)
{
    const cal_event_t *e = &c->events[c->seen[index].event];
    char title[TITLE_KEEP + 1], at[8];
    snprintf(title, sizeof title, "%.*s", (int)e->title, title_of(c, e));
    if (index == c->selected)
        ring(s, x, y, w, h);
    round_rect(s, x, y, w, h, 5, palette[e->colour]);
    gfx_rect_t was = s->clip;
    int top = (int)y > was.y ? (int)y : was.y, bottom = (int)(y + h) + 1;
    gfx_rect_t inside = {(int16_t)x, (int16_t)top, (int16_t)w, (int16_t)(bottom - top)};
    gfx_surface_clip(s, &inside);
    uint32_t colour = ink_on(e->colour);
    text(s, (int)(x + 5), (int)(y + (h < 18 ? h - 3 : 15)), title, OS_FONT_12_BOLD, colour,
         GFX_LEFT, (int)w - 8);
    if (time && h >= 33) {
        clock_text(c->seen[index].start % DAY, at, sizeof at);
        text(s, (int)(x + 5), (int)(y + 29), at, OS_FONT_12, colour, GFX_LEFT, (int)w - 8);
    }
    gfx_surface_clip(s, &was);
}

/* Events of one day side by side where they overlap. */
static void draw_column(cal_t *c, gfx_surface_t *s, int col, int top)
{
    int32_t day = c->chosen + col;
    int16_t lane[SEEN_MAX];
    uint8_t lanes[SEEN_MAX];
    int32_t ends[4], group_end = INT32_MIN;
    int used = 0, group = 0;
    for (int i = 0; i < c->seen_count; i++) {
        const cal_event_t *e = &c->events[c->seen[i].event];
        int32_t start = c->seen[i].start, end = start + (e->length > 15 ? e->length : 15);
        lane[i] = -1;
        if (e->flags & ALL_DAY || !covers(e, start, day))
            continue;
        if (start >= group_end) {
            for (int k = group; k < i; k++)
                lanes[k] = (uint8_t)used;
            used = 0;
            group = i;
        }
        int at = 0;
        while (at < used && ends[at] > start)
            at++;
        if (at == 4)
            at = 3;
        ends[at] = end;
        used = at + 1 > used ? at + 1 : used;
        lane[i] = (int16_t)at;
        group_end = end > group_end ? end : group_end;
    }
    for (int k = group; k < c->seen_count; k++)
        lanes[k] = (uint8_t)used;
    gfx_rect_t area = {GX, (int16_t)(top - 9), GFX_W - GX, (int16_t)(GFX_ROWS - top + 9)};
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < c->seen_count; i++) {
            if (lane[i] < 0 || (i == c->selected) != pass)
                continue;
            const cal_event_t *e = &c->events[c->seen[i].event];
            int32_t start = c->seen[i].start, end = start + e->length;
            int32_t from = start > day * DAY ? start - day * DAY : 0;
            int32_t to = end < (day + 1) * DAY ? end - day * DAY : DAY;
            float w = (float)(CW - 4) / lanes[i];
            float x = GX + CW * col + 2 + lane[i] * w;
            float y = top + 1 + (from - c->scroll * 60) * HOUR / 60.0f;
            float h = (to - from) * HOUR / 60.0f - 2;
            gfx_surface_clip(s, &area);
            draw_box(c, s, i, x, y, w - (lanes[i] > 1), h < 10 ? 10 : h, start >= day * DAY);
        }
    }
    gfx_surface_clip(s, NULL);
}

static void draw_days(cal_t *c, gfx_surface_t *s)
{
    char number[8];
    int all_day[3] = {0, 0, 0}, rows = 0;
    collect(c, c->chosen, c->chosen + 2, INT32_MIN);
    gfx_clear(s, ink(white).value);
    for (int i = 0; i < c->seen_count; i++)
        for (int col = 0; col < 3; col++)
            if (c->events[c->seen[i].event].flags & ALL_DAY &&
                covers(&c->events[c->seen[i].event], c->seen[i].start, c->chosen + col))
                all_day[col]++;
    for (int col = 0; col < 3; col++)
        rows = all_day[col] > rows ? (all_day[col] > 2 ? 2 : all_day[col]) : rows;
    int top = 36 + 18 * rows;
    for (int i = 0; i < 3; i++) {
        int32_t day = c->chosen + i;
        int x = GX + CW * i + 34, y, m, d;
        bool today = c->clock && day == c->today;
        cal_date(day, &y, &m, &d);
        snprintf(number, sizeof number, "%d", d);
        text(s, x - 12, 18, say((text_t)(TEXT_WEEKDAY_1 + cal_weekday(day))), OS_FONT_12,
             today ? blue : grey, GFX_CENTER, 30);
        if (today) {
            circle(s, x + 11.0f, 18 - 4.3f, 10.5f, blue);
            text(s, x + 11, 18, number, OS_FONT_14_BOLD, white, GFX_CENTER, 30);
        } else {
            text(s, x + 11, 18, number, OS_FONT_15, black, GFX_CENTER, 30);
        }
    }
    for (int j = 0; j < 5; j++) {
        int y = top + HOUR * j, hour = c->scroll + j;
        if (y > GFX_H || hour > 24)
            break;
        gfx_rect(s, GX - 4, y, GFX_W - GX + 4, 1, ink(line_grey));
        snprintf(number, sizeof number, "%d", hour);
        if (hour < 24)
            text(s, GX - 8, y + 4, number, OS_FONT_12, grey, GFX_RIGHT, 30);
    }
    for (int i = 0; i < 3; i++)
        gfx_rect(s, GX + CW * i, 26, 1, 108, ink(line_grey));
    gfx_rect(s, 0, 26, GFX_W, 1, ink(line_grey));
    if (rows)
        gfx_rect(s, 0, top - 9, GFX_W, 1, ink(line_grey));
    for (int col = 0; col < 3; col++) {
        int shown = 0;
        for (int i = 0; i < c->seen_count; i++) {
            const cal_event_t *e = &c->events[c->seen[i].event];
            if (!(e->flags & ALL_DAY) || !covers(e, c->seen[i].start, c->chosen + col))
                continue;
            float x = GX + CW * col + 2, y = 29 + 18.0f * shown;
            if (shown == 1 && all_day[col] > 2) {
                snprintf(number, sizeof number, "+%d", (all_day[col] - 1) % 1000);
                text(s, (int)x + 5, (int)y + 12, number, OS_FONT_12_BOLD, grey, GFX_LEFT, 50);
                break;
            }
            draw_box(c, s, i, x, y, CW - 4, 15, false);
            shown++;
        }
    }
    for (int col = 0; col < 3; col++)
        draw_column(c, s, col, top);
    int now_col = c->today - c->chosen;
    if (c->clock && now_col >= 0 && now_col < 3) {
        gfx_fx_t y = GFX_FX(top) + (c->minute - c->scroll * 60) * GFX_FX(HOUR) / 60;
        if (y >= GFX_FX(top - 9) && y < GFX_FX(GFX_H)) {
            gfx_circle(s, GFX_FX(GX + CW * now_col + 1), y + GFX_FX(0.5), GFX_FX(3.6), ink(red));
            gfx_rect(s, GX + CW * now_col, (int)(y >> 8), CW, 2, ink(red));
        }
    }
    strip(c, s);
}

/* --- Upcoming --- */

static int row_top(const cal_t *c, int row)
{
    int y = 29;
    for (int i = c->first_row; i < row; i++) {
        y += 25;
        if (day_of(c->seen[i + 1].start) != day_of(c->seen[i].start))
            y += 2;
    }
    return y;
}

static void lead_text(const cal_t *c, char *out, size_t size)
{
    const cal_event_t *e = &c->events[c->seen[0].event];
    int32_t start = c->seen[0].start, now = c->today * DAY + c->minute, ahead = start - now;
    int32_t days = day_of(start) - c->today;
    const char *l = os_language();
    if (e->flags & ALL_DAY && days <= 1)
        snprintf(out, size, "%s", say(days <= 0 ? TEXT_TODAY : TEXT_TOMORROW));
    else if (ahead <= 0)
        snprintf(out, size, "%s", say(TEXT_NOW));
    else if (ahead < 60)
        text_in_minutes(l, out, size, (int)ahead);
    else if (ahead < DAY)
        text_in_hours(l, out, size, (int)(ahead / 60));
    else if (days == 1)
        snprintf(out, size, "%s", say(TEXT_TOMORROW));
    else
        text_in_days(l, out, size, (int)days);
}

static void draw_next(cal_t *c, gfx_surface_t *s)
{
    char label[48], number[8];
    upcoming(c);
    if (c->selected < 0 || c->selected >= c->seen_count)
        c->selected = 0;
    if (c->first_row > c->selected)
        c->first_row = c->selected;
    while (row_top(c, c->selected) + 25 > GFX_H + 1 && c->first_row < c->selected)
        c->first_row++;
    gfx_clear(s, ink(white).value);
    text(s, 12, 20, say(TEXT_UPCOMING), OS_FONT_15_BOLD, black, GFX_LEFT, 140);
    if (c->clock && c->seen_count)
        lead_text(c, label, sizeof label);
    else
        label[0] = 0;
    corner(c, label, sizeof label, label);
    text(s, 228, 20, label, OS_FONT_12, grey, GFX_RIGHT, 90);
    if (c->clock && !c->seen_count && c->reading == IDLE) {
        text(s, 12, 57, say(TEXT_NOTHING_PLANNED), OS_FONT_15, black, GFX_LEFT, GFX_W - 24);
        text(s, 12, 77, say(TEXT_TYPE_TO_ADD), OS_FONT_14, grey, GFX_LEFT, GFX_W - 24);
    }
    for (int i = c->first_row; i < c->seen_count; i++) {
        int y = row_top(c, i);
        if (y > GFX_H)
            break;
        const cal_event_t *e = &c->events[c->seen[i].event];
        int32_t day = day_of(c->seen[i].start);
        day = day < c->today ? c->today : day;
        if (i == c->first_row || day_of(c->seen[i - 1].start) != day_of(c->seen[i].start)) {
            int yy, m, d;
            bool today = day == c->today;
            cal_date(day, &yy, &m, &d);
            snprintf(number, sizeof number, "%d", d);
            text(s, 13, y + 16, say((text_t)(TEXT_WEEKDAY_1 + cal_weekday(day))), OS_FONT_12,
                 today ? blue : grey, GFX_CENTER, 26);
            if (today) {
                circle(s, 33, y + 16 - 4.3f, 9.5f, blue);
                text(s, 33, y + 16, number, OS_FONT_12_BOLD, white, GFX_CENTER, 20);
            } else {
                text(s, 33, y + 16, number, OS_FONT_14, black, GFX_CENTER, 24);
            }
        }
        if (i == c->selected) {
            round_rect(s, 48, y - 2.0f, 187, 27, 8.5f, black);
            round_rect(s, 50, (float)y, 183, 23, 7, white);
        }
        round_rect(s, 51, y + 1.0f, 181, 21, 6, palette[e->colour]);
        if (e->flags & ALL_DAY)
            snprintf(label, sizeof label, "%s", say(TEXT_ALL_DAY));
        else
            clock_text(c->seen[i].start % DAY, label, sizeof label);
        uint32_t colour = ink_on(e->colour);
        int w = text(s, 224, y + 16, label, OS_FONT_12, colour, GFX_RIGHT, 100);
        char title[TITLE_KEEP + 1];
        snprintf(title, sizeof title, "%.*s", (int)e->title, title_of(c, e));
        text(s, 59, y + 16, title, OS_FONT_14_BOLD, colour, GFX_LEFT, 224 - w - 8 - 59);
    }
    strip(c, s);
}

/* --- Details --- */

/* Up to two lines of a title, broken after a space where one fits. Returns the last baseline. */
static int wrap(gfx_surface_t *s, const char *title, int y)
{
    gfx_style_t style = {os_font(OS_FONT_15_BOLD), GFX_LEFT, 0, ink(black)};
    for (int line = 0;; line++, y += 18) {
        size_t size = strlen(title), fit = gfx_text_fit(style.font, title, size, 0, 198);
        if (line == 1 || fit == size) {
            gfx_text_ellipsis(s, 30, y, title, size, 198, &style);
            return y;
        }
        size_t cut = fit;
        while (cut > 0 && title[cut] != ' ')
            cut--;
        cut = cut ? cut : fit;
        gfx_text(s, 30, y, title, cut, &style);
        for (title += cut; *title == ' '; title++)
            ;
    }
}

/* Keep and Delete under the question, the chosen one on a blue pill. */
static void choices(gfx_surface_t *s, int y, bool yes)
{
    const char *two[] = {say(TEXT_KEEP), say(TEXT_DELETE_IT)};
    for (int i = 0, x = 12; i < 2; i++) {
        int w = width_of(two[i], OS_FONT_12_BOLD);
        if (i == yes)
            gfx_round(
                s, &(gfx_round_t){GFX_FX(x), GFX_FX(y - 11), GFX_FX(w + 12), GFX_FX(14), GFX_FX(5)},
                ink(blue));
        text(s, x + 6, y, two[i], OS_FONT_12_BOLD, i == yes ? white : grey, GFX_LEFT, w);
        x += w + 16;
    }
}
static void draw_details(cal_t *c, gfx_surface_t *s)
{
    const cal_event_t *e = &c->opened;
    char line[96], day[64];
    gfx_clear(s, ink(white).value);
    round_rect(s, 12, 14, 11, 11, 3, palette[e->colour]);
    int y = wrap(s, c->title, 25) + 21;
    long_date(c, day_of(c->opened_start), line, sizeof line, 198);
    text(s, 30, y, line, OS_FONT_14, grey, GFX_LEFT, 198);
    y += 18;
    if (e->flags & ALL_DAY) {
        snprintf(line, sizeof line, "%s", say(TEXT_ALL_DAY));
    } else {
        char end[8];
        clock_text(c->opened_start % DAY, line, sizeof line);
        clock_text((c->opened_start + e->length) % DAY, end, sizeof end);
        snprintf(line + strlen(line), sizeof line - strlen(line), "–%s", end);
    }
    if (days_long(e) > 1 || day_of(c->opened_start + e->length - 1) > day_of(c->opened_start)) {
        long_date(c, day_of(c->opened_start + e->length - 1), day, sizeof day, 0);
        text_until(os_language(), line, sizeof line, day);
    }
    text(s, 30, y, line, OS_FONT_14, grey, GFX_LEFT, 198);
    y += 18;
    if (e->flags & ODD_RULE) {
        text(s, 30, y, say(TEXT_ODD_RULE), OS_FONT_14, grey, GFX_LEFT, 198);
        y += 18;
    } else if (e->freq != ONCE) {
        repeat_text(e->freq, e->interval, line, sizeof line);
        text(s, 30, y, line, OS_FONT_14, grey, GFX_LEFT, 198);
        y += 18;
    }
    if (e->file) {
        text_read_only(os_language(), line, sizeof line, c->files[e->file]);
        text(s, 30, y, line, OS_FONT_14, grey, GFX_LEFT, 198);
    }
    if (c->asking) {
        gfx_rect(s, 0, 96, GFX_W, GFX_ROWS - 96, ink(white));
        text_t question = e->freq != ONCE ? TEXT_DELETE_ALL_QUESTION : TEXT_DELETE_QUESTION;
        text(s, 12, 112, say(question), OS_FONT_15_BOLD, black, GFX_LEFT, 216);
        choices(s, 129, c->yes);
    } else if (c->failed) {
        text(s, 12, 129, say(TEXT_NOT_DELETED), OS_FONT_12_BOLD, red, GFX_LEFT, 216);
    } else if (!e->file && y < 112) {
        text(s, 12, 129, say(TEXT_CHANGE_HINT), OS_FONT_12, grey, GFX_LEFT, 216);
    }
}

/* --- Adding --- */

static void draw_line(cal_t *c, gfx_surface_t *s)
{
    uint32_t colour = palette[c->colour];
    const gfx_font_t *font = os_font(OS_FONT_17_BOLD);
    const char *shown = c->line;
    size_t size = strlen(shown);
    gfx_style_t style = {font, GFX_LEFT, 0, ink(black)};
    gfx_rect(s, 0, 0, GFX_W, 45, ink(white));
    /* The end of a long line stays in view, after an ellipsis. */
    int x = 12;
    if (gfx_text_width(font, shown, size, 0) > 208) {
        style.ink = ink(grey);
        x += gfx_text(s, 12, 27, "…", strlen("…"), &style);
        style.ink = ink(black);
    }
    while (gfx_text_width(font, shown, size, 0) > 220 - x) {
        const char *next = shown;
        gfx_utf8(&next, shown + size);
        size -= (size_t)(next - shown);
        shown = next;
    }
    int w = x - 12 + gfx_text(s, x, 27, shown, size, &style);
    if (c->focus == TYPING)
        gfx_rect(s, 14 + w, 12, 2, 19, ink(colour));
    gfx_rect(s, 12, 37, 216, 2, ink(c->focus == TYPING ? colour : line_grey));
}

static void draw_preview(cal_t *c, gfx_surface_t *s)
{
    const cal_line_t *p = &c->parsed;
    char time[24] = "", length[32] = "", day[80], rule[40];
    gfx_rect(s, 0, 45, GFX_W, 46, ink(white));
    round_rect(s, 12, 52, 11, 11, 3, palette[c->colour]);
    if (p->minute < 0) {
        snprintf(time, sizeof time, "%s", say(TEXT_ALL_DAY));
    } else {
        clock_text(p->minute, time, sizeof time);
        /* A message has the whole row. */
        if (p->length > 0 && !time_locked(c) && !c->failed && !p->needs_clock)
            length_text(p->length, length, sizeof length);
    }
    int tw = text(s, 228, 63, time, OS_FONT_15_BOLD, black, GFX_RIGHT, 100);
    if (p->title[0])
        text(s, 30, 63, p->title, OS_FONT_15_BOLD, black, GFX_LEFT, 228 - tw - 8 - 30);
    else
        text(s, 30, 63, say(TEXT_ADD_TITLE), OS_FONT_15, grey, GFX_LEFT, 228 - tw - 8 - 30);
    int lw = text(s, 228, 80, length, OS_FONT_14, grey, GFX_RIGHT, 100);
    int room = 228 - (lw ? lw + 8 : 0) - 30;
    if (time_locked(c)) {
        text(s, 30, 80, say(TEXT_MOVED_DAYS), OS_FONT_14, red, GFX_LEFT, room);
    } else if (c->failed) {
        text_t why = c->failed == OS_NO_CARD ? TEXT_NOT_SAVED_CARD
                     : c->failed == OS_FULL  ? TEXT_NOT_SAVED_FULL
                                             : TEXT_NOT_SAVED;
        text(s, 30, 80, say(why), OS_FONT_14, red, GFX_LEFT, 198);
    } else if (p->needs_clock) {
        text(s, 30, 80, say(TEXT_SET_THE_TIME), OS_FONT_14, red, GFX_LEFT, room);
    } else {
        repeat_text(p->freq, p->interval, rule, sizeof rule);
        int32_t last = p->day + (p->length - 1) / DAY;
        if (p->minute < 0 && last > p->day) {
            /* Whole days: from the first to the last. */
            short_date(c, p->day, day, sizeof day);
            short_date(c, last, rule, sizeof rule);
            snprintf(day + strlen(day), sizeof day - strlen(day), " – %s", rule);
        } else if (rule[0]) {
            short_date(c, p->day, day, sizeof day);
            snprintf(day + strlen(day), sizeof day - strlen(day), ", %s", rule);
        } else {
            long_date(c, p->day, day, sizeof day, room);
        }
        text(s, 30, 80, day, OS_FONT_14, grey, GFX_LEFT, room);
    }
}

static void draw_bottom(cal_t *c, gfx_surface_t *s)
{
    uint32_t colour = can_save(c) || c->saving ? palette[c->colour] : line_grey;
    gfx_rect(s, 0, 91, GFX_W, GFX_ROWS - 91, ink(white));
    for (int i = 0; i < COLOURS; i++) {
        float x = 22 + i * 26.0f;
        if (i == c->colour) {
            circle(s, x, 115, 10.5f, c->focus == COLOURS_ROW ? black : palette[i]);
            circle(s, x, 115, 8.5f, white);
            circle(s, x, 115, 6.5f, palette[i]);
        } else {
            circle(s, x, 115, 7.5f, palette[i]);
        }
    }
    int w = width_of(say(TEXT_SAVE), OS_FONT_14_BOLD) + 6;
    w = w < 70 ? 70 : w;
    if (c->focus == SAVE_BUTTON)
        ring(s, 228 - w, 101, w, 27);
    round_rect(s, 228 - (float)w, 101, (float)w, 27, 9, colour);
    text(s, 228 - w / 2, 119, say(c->saving ? TEXT_SAVING : TEXT_SAVE), OS_FONT_14_BOLD,
         colour == line_grey ? grey : ink_on(c->colour), GFX_CENTER, w - 4);
}

static void draw_add(cal_t *c, gfx_surface_t *s)
{
    if (c->full) {
        gfx_clear(s, ink(white).value);
        draw_bottom(c, s);
    }
    draw_line(c, s);
    draw_preview(c, s);
    if (!c->full && c->top_changed)
        draw_bottom(c, s);
    c->top_changed = false;
}

/* An event changed before the app closed must still be where it was, or the line becomes a new
 * event: the file may have been changed elsewhere meanwhile. */
static void find_edited(cal_t *c)
{
    c->check_edit = false;
    if (refind(c)) {
        c->opened_start = c->opened.start;
        read_title(c, &c->opened);
        return;
    }
    c->editing = false;
    parse(c);
    c->full = true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    cal_t *c = app;
    int32_t old_today = c->today;
    bool busy = c->reading != IDLE || c->saving, was_reading = c->reading != IDLE;
    tick(c, now);
    c->full |= c->today != old_today;
    if (c->reading == LISTING)
        list_step(c);
    else if (c->reading == READING)
        read_step(c);
    else if (c->pending)
        run_pending(c);
    else if (c->saving)
        job_step(c);
    if (was_reading && c->reading == IDLE) {
        /* A notice put away comes back after a reading, but not after each look for a card. */
        c->notice_away &= c->retrying;
        c->retrying = false;
        if (c->problem)
            c->retry_at = now + RETRY;
        if (c->check_edit)
            find_edited(c);
    }
    /* After a problem, such as no card, the card is looked at again now and then. */
    if (c->reading == IDLE && !c->saving && c->problem && now >= c->retry_at) {
        start_reading(c, c->centre);
        c->retrying = true;
    }
    bool finished = busy && c->reading == IDLE && !c->saving;
    if (finished) {
        if (c->screen == DAYS_VIEW && c->selected < 0 && !c->only_own)
            settle_days(c);
        c->only_own = false;
        remind(c);
        c->full = true;
    }
    /* Beyond the days in memory, read again around the day in view. */
    int32_t need = c->screen == NEXT_VIEW ? c->today : c->chosen;
    if (c->reading == IDLE && !c->saving && c->screen <= NEXT_VIEW &&
        (need - 42 < c->low || need + 42 > c->high) && need != c->centre) {
        start_reading(c, need);
        c->full = true;
    }
    c->full |= c->screen != c->shown_screen;
    bool changed = c->full || c->top_changed || c->version != c->drawn_version ||
                   (c->minute != c->shown_minute && c->screen != DETAILS);
    if (c->screen == MONTH_VIEW)
        draw_month(c, s);
    else if (changed && c->screen == DAYS_VIEW)
        draw_days(c, s);
    else if (changed && c->screen == NEXT_VIEW)
        draw_next(c, s);
    else if (changed && c->screen == DETAILS)
        draw_details(c, s);
    else if (changed && c->screen == ADD)
        draw_add(c, s);
    if (!changed && c->reading != IDLE && (c->screen == MONTH_VIEW || c->screen == NEXT_VIEW))
        draw_corner(c, s);
    c->full = false;
    c->shown_screen = c->screen;
    c->shown_minute = c->minute;
    c->drawn_version = c->version;
    if (c->reading != IDLE || c->saving)
        return now;
    int64_t next = c->screen == NEXT_VIEW || c->screen == ADD || c->screen == DAYS_VIEW
                       ? next_minute(c, now)
                   : c->screen == MONTH_VIEW ? next_day(c, now)
                                             : OS_NEVER;
    if (c->problem && c->retry_at < next)
        next = c->retry_at > now ? c->retry_at : now;
    return next;
}

const os_app_t app_calendar = {SUMIOS_API, sizeof(cal_t), open, close, key, draw};
