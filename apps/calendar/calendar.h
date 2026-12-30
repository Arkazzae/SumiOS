/* What the parts of the calendar share: days, events and how they repeat, the iCalendar reader and
 * the line that a new event is typed in. Only cal_from_utc and cal_to_utc for the zone, and
 * cal_parse for the language, touch the system, so the test calls the rest directly. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Days count from 1 January 1970, minutes from its midnight, both in local time. */
enum { DAY = 1440, NO_DAY = INT32_MIN, NO_MINUTE = INT32_MIN };

int32_t cal_day(int year, int month, int day);
void cal_date(int32_t day, int *year, int *month, int *date);
int cal_weekday(int32_t day); /* 0 is Monday. */
int cal_month_days(int year, int month);

/* The one place where a time in UTC becomes local time or back, with the offset of the zone in
 * Settings at that moment. Minutes since 1970. */
int32_t cal_from_utc(int32_t minute);
/* And back. Of an hour that comes twice in autumn the second, of one left out in spring the time
 * the clock shows instead. */
int32_t cal_to_utc(int32_t minute);

enum { ONCE, DAILY, WEEKLY, MONTHLY, YEARLY };
/* ODD_RULE: a rule this app cannot follow, shown once. CANCELLED: STATUS:CANCELLED. MOVED: some
 * occurrence of it is replaced by another event, which the app looks for. */
enum { ALL_DAY = 1, ODD_RULE = 2, CANCELLED = 4, MOVED = 8 };
enum { COLOURS = 5, EXDATES_MAX = 16, TITLE_KEEP = 47 };

typedef struct {
    int32_t start;     /* Minute it first begins. */
    int32_t length;    /* Minutes. */
    int32_t until;     /* Last minute an occurrence may begin, INT32_MAX for no end. */
    uint32_t at, size; /* Its block in the file, from BEGIN:VEVENT to after END:VEVENT. */
    uint32_t uid;      /* A hash of its UID. */
    int32_t replaces;  /* RECURRENCE-ID: the occurrence it stands in for, or NO_MINUTE. */
    uint16_t text;     /* Where its title and then its exdates are in the pool of the app. */
    uint8_t title, exdates;
    uint8_t freq, interval, days; /* days: one bit per weekday, Monday first. */
    uint8_t colour, file, flags;
} cal_event_t;

/* The first occurrence that begins on day `from` or later, as its first minute. False when there
 * is none. `exdates` are days. */
bool cal_next(const cal_event_t *e, const int32_t *exdates, int32_t from, int32_t *start);

/* --- Reading iCalendar --- */

enum { VALUE_MAX = 256, PROPERTY_MAX = 16 };

/* One event as it was read. The title is unescaped and cut to TITLE_KEEP bytes. */
typedef struct {
    cal_event_t event;
    char title[TITLE_KEEP + 1];
    int32_t exdates[EXDATES_MAX];
    int8_t colour; /* -1 when the file says none. */
} cal_found_t;

typedef struct {
    void (*found)(void *context, const cal_found_t *found);
    void *context;
    char *summary;   /* When not NULL, gets the whole title, up to VALUE_MAX bytes. */
    uint32_t offset; /* Of the next byte. */
    uint32_t line;   /* Where the line being read began. */
    uint32_t end;    /* Where END:VCALENDAR begins, 0 before it was seen. */
    uint32_t broken; /* Events that cannot be shown because a part they need is missing. */
    uint8_t state, resume, depth, event_depth, name_size, item_size, rules;
    int8_t rule_day, rule_month;
    bool quoted, over, has_start, has_end, has_duration;
    int32_t end_minute, duration, count;
    char name[PROPERTY_MAX];
    char item[24];
    char value[VALUE_MAX];
    uint16_t value_size;
    cal_found_t now;
} cal_reader_t;

void cal_read_start(cal_reader_t *r);
void cal_read(cal_reader_t *r, const char *bytes, size_t size);
void cal_read_end(cal_reader_t *r);

/* FNV-1a, for UIDs and titles. */
uint32_t cal_hash(const char *bytes, size_t size);

/* "\," and the like become the characters, a line break a space. Returns the size. */
size_t cal_unescape(const char *in, size_t size, char *out, size_t room);

/* A colour from COLOR, a CSS colour name, as one of the five. */
int cal_colour(const char *name);
extern const char *const cal_colour_names[COLOURS];

/* --- The line a new event is typed in --- */

enum { TYPED_MAX = 160, UNIT_MONTH = -1, UNIT_YEAR = -2 };

typedef struct {
    int32_t day;    /* NO_DAY when nothing says which. */
    int16_t minute; /* Of the day, -1 for a whole day. */
    int32_t length; /* Minutes. */
    uint8_t freq, interval;
    bool needs_clock;          /* It says something only today can explain. */
    bool says_length;          /* A length or an end is written, rather than the usual hour. */
    char title[TYPED_MAX + 4]; /* What is left, with its first letter capital. */
} cal_line_t;

/* `today` is NO_DAY when the device does not know the time, `minute` is the time of day now. */
void cal_parse(const char *text, int32_t today, int minute, cal_line_t *out);

/* --- Writing iCalendar --- */

/* "NAME:value" with CRLF, folded after 75 bytes. `escape` is for text such as a title. Returns
 * the size, 0 when it does not fit in `room`. */
size_t cal_line(char *out, size_t room, const char *name, const char *value, bool escape);

/* Copies one event, from BEGIN:VEVENT on, and leaves out the properties in `replace`, one bit
 * each for SUMMARY, DTSTART, DTEND, DURATION, RRULE, COLOR and EXDATE, wherever they are. `lines`
 * go in just before END:VEVENT. Everything else, nested parts included, stays byte for byte. */
enum { NEW_TITLE = 1, NEW_TIME = 2 | 4 | 8, NEW_RULE = 16, NEW_COLOUR = 32, NEW_EXDATES = 64 };

typedef struct {
    bool (*put)(void *context, const char *bytes, size_t size);
    void *context;
    const char *lines;
    size_t lines_size;
    uint8_t replace, state, depth, head_size;
    bool copy, failed;
    char head[40];
    uint16_t out_size;
    char out[256];
} cal_rewrite_t;

void cal_rewrite(cal_rewrite_t *w, const char *bytes, size_t size);
bool cal_rewrite_end(cal_rewrite_t *w); /* False when a write failed. */

/* --- Putting a new file in the place of the old one --- */

/* The two steps, given by the app. `remove` is true when the file is gone, also when it was not
 * there. */
typedef struct {
    bool (*remove)(const char *path);
    bool (*rename)(const char *from, const char *to);
} cal_steps_t;

enum { SWAPPED, OLD_KEPT, NEW_KEPT };

/* A card cannot rename over a file, so the old one goes first. From then on `made` is the only
 * copy and is never removed: a rename that fails is tried once more, and then left for the repair
 * at the next listing. Says which of the files is whole afterwards. */
int cal_swap(const cal_steps_t *steps, const char *made, const char *old);
