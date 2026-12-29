/* iCalendar, RFC 5545, read a few bytes at a time and written line by line. A file comes from a
 * stranger: every number in it is checked before it is used, and a line of any length costs only
 * the bytes kept of it. */

/* Keep the calendar and its five dictionaries in one page of flash. */
#ifdef __XTENSA__
#pragma GCC optimize("Os")
#endif

#include <stdio.h>
#include <string.h>

#include "calendar.h"

enum { NAME, PARAMS, VALUE, NEWLINE };
enum { COUNT_MAX = 1000, YEAR_MIN = 1900, YEAR_MAX = 4000, DURATION_MAX = 50000000 };

const char *const cal_colour_names[COLOURS] = {"blue", "red", "green", "gold", "purple"};

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

static bool same(const char *a, const char *b)
{
    for (; *a && upper(*a) == upper(*b); a++, b++)
        ;
    return !*a && !*b;
}

static bool digits(const char *s, int n, int *out)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return false;
        v = v * 10 + s[i] - '0';
    }
    *out = v;
    return true;
}

/* 20261222, 20261222T183000 or 20261222T173000Z. */
static bool parse_when(const char *v, int32_t *minute, bool *date_only)
{
    int y, m, d, h = 0, min = 0, s = 0;
    size_t n = strlen(v);
    if ((n != 8 && n != 15 && n != 16) || !digits(v, 4, &y) || !digits(v + 4, 2, &m) ||
        !digits(v + 6, 2, &d) || y < YEAR_MIN || y > YEAR_MAX || m < 1 || m > 12 || d < 1 ||
        d > cal_month_days(y, m))
        return false;
    *date_only = n == 8;
    if (n > 8 && (upper(v[8]) != 'T' || !digits(v + 9, 2, &h) || !digits(v + 11, 2, &min) ||
                  !digits(v + 13, 2, &s) || h > 23 || min > 59 || s > 60 ||
                  (n == 16 && upper(v[15]) != 'Z')))
        return false;
    *minute = cal_day(y, m, d) * DAY + h * 60 + min;
    if (n == 16)
        *minute = cal_from_utc(*minute);
    return true;
}

/* P1W, P2D, PT1H30M, P1DT12H. Seconds are dropped. */
static bool parse_duration(const char *v, int32_t *out)
{
    int32_t total = 0, n = 0;
    bool time = false, any = false;
    if (*v == '+')
        v++;
    if (upper(*v++) != 'P')
        return false;
    for (; *v; v++) {
        char c = upper(*v);
        if (c >= '0' && c <= '9') {
            if (n > 1000000)
                return false;
            n = n * 10 + c - '0';
            continue;
        }
        if (c == 'T') {
            time = true;
            continue;
        }
        int32_t unit = c == 'W' && !time   ? 7 * DAY
                       : c == 'D' && !time ? DAY
                       : c == 'H' && time  ? 60
                       : c == 'M' && time  ? 1
                       : c == 'S' && time  ? 0
                                           : -1;
        /* At most about a hundred years, checked before it is added. */
        if (unit < 0 || (int64_t)n * unit > DURATION_MAX - total)
            return false;
        total += n * unit;
        n = 0;
        any = true;
    }
    *out = total;
    return any && !n;
}

static int hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* The nearest of the five, for "#RRGGBB". */
static int nearest(const char *v)
{
    static const uint8_t rgb[COLOURS][3] = {
        {0x1B, 0x66, 0xD9}, {0xD4, 0x37, 0x2B}, {0x1B, 0x7F, 0x3B},
        {0xF5, 0xBF, 0x2B}, {0x8A, 0x35, 0xB0},
    };
    int best = 0;
    long least = -1;
    for (int i = 0; i < 6; i++)
        if (hex(v[i]) < 0)
            return 0;
    for (int i = 0; i < COLOURS; i++) {
        long d = 0;
        for (int k = 0; k < 3; k++) {
            long c = hex(v[2 * k]) * 16 + hex(v[2 * k + 1]) - rgb[i][k];
            d += c * c;
        }
        if (least < 0 || d < least) {
            least = d;
            best = i;
        }
    }
    return best;
}

int cal_colour(const char *name)
{
    static const struct {
        const char *word;
        uint8_t colour;
    } words[] = {
        {"red", 1},    {"crimson", 1}, {"tomato", 1},  {"coral", 1},    {"salmon", 1},
        {"maroon", 1}, {"pink", 1},    {"green", 2},   {"lime", 2},     {"olive", 2},
        {"teal", 2},   {"yellow", 3},  {"gold", 3},    {"orange", 3},   {"khaki", 3},
        {"amber", 3},  {"purple", 4},  {"violet", 4},  {"magenta", 4},  {"orchid", 4},
        {"plum", 4},   {"indigo", 4},  {"fuchsia", 4}, {"lavender", 4},
    };
    char lower[32];
    size_t n = 0;
    for (; name[n] && n < sizeof lower - 1; n++)
        lower[n] = name[n] >= 'A' && name[n] <= 'Z' ? (char)(name[n] + 32) : name[n];
    lower[n] = 0;
    if (lower[0] == '#' && n == 7)
        return nearest(lower + 1);
    for (size_t i = 0; i < sizeof words / sizeof *words; i++)
        if (strstr(lower, words[i].word))
            return words[i].colour;
    return 0;
}

uint32_t cal_hash(const char *bytes, size_t size)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < size; i++)
        h = (h ^ (uint8_t)bytes[i]) * 16777619u;
    return h;
}

/* Where to cut `text` so that no character loses its last bytes. */
static size_t whole(const char *text, size_t size)
{
    size_t start = size;
    while (start > 0 && ((uint8_t)text[start - 1] & 0xC0) == 0x80)
        start--;
    if (!start || (uint8_t)text[start - 1] < 0xC0)
        return size;
    uint8_t lead = (uint8_t)text[start - 1];
    size_t want = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
    return size - (start - 1) >= want ? size : start - 1;
}

size_t cal_unescape(const char *in, size_t size, char *out, size_t room)
{
    size_t n = 0, i = 0;
    for (; i < size && n + 1 < room; i++) {
        char c = in[i];
        if (c == '\\' && i + 1 < size) {
            c = in[++i];
            c = c == 'n' || c == 'N' ? ' ' : c;
        }
        out[n++] = c;
    }
    if (i < size)
        n = whole(out, n);
    out[n] = 0;
    return n;
}

/* --- Reading --- */

void cal_read_start(cal_reader_t *r)
{
    void (*found)(void *, const cal_found_t *) = r->found;
    void *context = r->context;
    char *summary = r->summary;
    memset(r, 0, sizeof *r);
    r->found = found;
    r->context = context;
    r->summary = summary;
}

static void start_event(cal_reader_t *r)
{
    memset(&r->now, 0, sizeof r->now);
    r->now.event.at = r->line;
    r->now.event.until = INT32_MAX;
    r->now.event.interval = 1;
    r->now.event.replaces = NO_MINUTE;
    r->now.colour = -1;
    r->has_start = r->has_end = r->has_duration = false;
    r->count = 0;
    r->rule_day = r->rule_month = 0;
    r->rules = 0;
    r->event_depth = (uint8_t)(r->depth + 1);
}

static void parse_rule(cal_reader_t *r, char *v)
{
    cal_event_t *e = &r->now.event;
    static const char *const freqs[] = {"DAILY", "WEEKLY", "MONTHLY", "YEARLY"};
    static const char *const days[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
    if (r->rules++)
        e->flags |= ODD_RULE;
    for (char *part = v; part && *part;) {
        char *next = strchr(part, ';'), *value = strchr(part, '=');
        if (next)
            *next++ = 0;
        if (!value) {
            e->flags |= ODD_RULE;
            part = next;
            continue;
        }
        *value++ = 0;
        int n = 0;
        bool number = *value && strlen(value) <= 6 && digits(value, (int)strlen(value), &n);
        bool date_only;
        int32_t minute;
        if (same(part, "FREQ")) {
            e->freq = ONCE;
            for (int i = 0; i < 4; i++)
                if (same(value, freqs[i]))
                    e->freq = (uint8_t)(DAILY + i);
            e->flags |= e->freq == ONCE ? ODD_RULE : 0;
        } else if (same(part, "INTERVAL") && number && n >= 1 && n <= 255) {
            e->interval = (uint8_t)n;
        } else if (same(part, "COUNT") && number && n >= 1 && n <= COUNT_MAX) {
            r->count = n;
        } else if (same(part, "UNTIL") && parse_when(value, &minute, &date_only)) {
            e->until = minute + (date_only ? DAY - 1 : 0);
        } else if (same(part, "BYDAY")) {
            for (char *day = value; day && *day;) {
                char *comma = strchr(day, ',');
                if (comma)
                    *comma++ = 0;
                int k = 0;
                while (k < 7 && !same(day, days[k]))
                    k++;
                if (k == 7)
                    e->flags |= ODD_RULE;
                else
                    e->days |= (uint8_t)(1 << k);
                day = comma;
            }
        } else if (same(part, "BYMONTHDAY") && number && n >= 1 && n <= 31) {
            r->rule_day = (int8_t)n;
        } else if (same(part, "BYMONTH") && number && n >= 1 && n <= 12) {
            r->rule_month = (int8_t)n;
        } else if (!same(part, "WKST")) {
            e->flags |= ODD_RULE;
        }
        part = next;
    }
}

/* What the rule says, checked against the first occurrence once both are known. */
static void settle_rule(cal_reader_t *r)
{
    cal_event_t *e = &r->now.event;
    int y, m, d;
    cal_date(e->start / DAY - (e->start % DAY < 0), &y, &m, &d);
    if (!r->rules)
        return;
    if (e->freq == ONCE || (r->rule_day && r->rule_day != d) ||
        (r->rule_month && r->rule_month != m) ||
        (e->days && e->freq != DAILY && e->freq != WEEKLY) || (r->rule_month && e->freq != YEARLY))
        e->flags |= ODD_RULE;
    if (e->flags & ODD_RULE || !r->count)
        return;
    cal_event_t open = *e;
    open.until = INT32_MAX;
    open.exdates = 0;
    int32_t at = e->start;
    for (int i = 1; i < r->count; i++)
        if (!cal_next(&open, NULL, at / DAY - (at % DAY < 0) + 1, &at))
            break;
    if (at < e->until)
        e->until = at;
}

static void end_event(cal_reader_t *r)
{
    cal_found_t *f = &r->now;
    cal_event_t *e = &f->event;
    r->event_depth = 0;
    if (!r->has_start) {
        r->broken++;
        return;
    }
    e->size = r->offset - e->at;
    if (r->has_end)
        e->length = r->end_minute - e->start;
    else if (r->has_duration)
        e->length = r->duration;
    else
        e->length = e->flags & ALL_DAY ? DAY : 0;
    if (e->length < 0)
        e->length = 0;
    if (e->flags & ALL_DAY)
        e->length = e->length < DAY ? DAY : (e->length + DAY - 1) / DAY * DAY;
    settle_rule(r);
    if (r->found)
        r->found(r->context, f);
}

static void exdate(cal_reader_t *r)
{
    cal_event_t *e = &r->now.event;
    int32_t minute;
    bool date_only;
    r->item[r->item_size] = 0;
    if (r->item_size && parse_when(r->item, &minute, &date_only)) {
        if (e->exdates < EXDATES_MAX)
            r->now.exdates[e->exdates++] = minute / DAY - (minute % DAY < 0);
        else
            e->flags |= ODD_RULE;
    }
    r->item_size = 0;
}

static void property(cal_reader_t *r)
{
    cal_found_t *f = &r->now;
    cal_event_t *e = &f->event;
    char *v = r->value;
    int32_t minute;
    bool date_only;
    v[r->value_size] = 0;
    if (same(r->name, "BEGIN")) {
        /* An event cannot hold another: the one that is open was cut short. */
        if (r->event_depth && same(v, "VEVENT")) {
            r->broken++;
            r->depth = (uint8_t)(r->event_depth - 1);
            r->event_depth = 0;
        }
        if (!r->event_depth && same(v, "VEVENT"))
            start_event(r);
        r->depth += r->depth < 250;
        return;
    }
    if (same(r->name, "END")) {
        if (r->event_depth && r->depth == r->event_depth && same(v, "VEVENT"))
            end_event(r);
        if (same(v, "VCALENDAR") && !r->end)
            r->end = r->line;
        r->depth -= r->depth > 0;
        return;
    }
    if (!r->event_depth || r->depth != r->event_depth)
        return;
    if (same(r->name, "SUMMARY")) {
        e->title = (uint8_t)cal_unescape(v, r->value_size, f->title, sizeof f->title);
        if (r->summary)
            cal_unescape(v, r->value_size, r->summary, VALUE_MAX);
    } else if (same(r->name, "DTSTART") && parse_when(v, &minute, &date_only)) {
        r->has_start = true;
        e->start = minute;
        e->flags = (uint8_t)((e->flags & ~ALL_DAY) | (date_only ? ALL_DAY : 0));
    } else if (same(r->name, "DTEND") && parse_when(v, &minute, &date_only)) {
        r->has_end = true;
        r->end_minute = minute;
    } else if (same(r->name, "DURATION")) {
        r->has_duration = parse_duration(v, &r->duration);
    } else if (same(r->name, "RRULE")) {
        if (r->over)
            e->flags |= ODD_RULE;
        else
            parse_rule(r, v);
    } else if (same(r->name, "EXDATE")) {
        exdate(r);
    } else if (same(r->name, "COLOR")) {
        f->colour = (int8_t)cal_colour(v);
    } else if (same(r->name, "UID")) {
        e->uid = cal_hash(v, r->value_size);
    } else if (same(r->name, "RECURRENCE-ID") && parse_when(v, &minute, &date_only)) {
        e->replaces = minute;
    } else if (same(r->name, "STATUS")) {
        e->flags = (uint8_t)((e->flags & ~CANCELLED) | (same(v, "CANCELLED") ? CANCELLED : 0));
    }
}

static void line_end(cal_reader_t *r)
{
    if (r->state == VALUE)
        property(r);
    r->state = NAME;
    r->name_size = r->value_size = r->item_size = 0;
    r->name[0] = 0;
    r->over = r->quoted = false;
    r->line = r->offset;
}

static void value_byte(cal_reader_t *r, char c)
{
    if (same(r->name, "EXDATE")) {
        if (c == ',')
            exdate(r);
        else if (r->item_size < sizeof r->item - 1)
            r->item[r->item_size++] = c;
        return;
    }
    if (r->value_size < VALUE_MAX - 1)
        r->value[r->value_size++] = c;
    else
        r->over = true;
}

static void byte(cal_reader_t *r, char c)
{
    if (c == '\r')
        return;
    if (r->state == NEWLINE) {
        if (c == ' ' || c == '\t') {
            r->state = r->resume;
            return;
        }
        r->state = r->resume;
        line_end(r);
    }
    if (c == '\n') {
        r->resume = r->state;
        r->state = NEWLINE;
        return;
    }
    switch (r->state) {
    case NAME:
        if (c == ':' || c == ';') {
            r->name[r->name_size] = 0;
            r->state = c == ':' ? VALUE : PARAMS;
        } else if (r->name_size < PROPERTY_MAX - 1) {
            r->name[r->name_size++] = upper(c);
        } else {
            r->name[0] = '-';
        }
        break;
    case PARAMS:
        if (c == '"')
            r->quoted = !r->quoted;
        else if (c == ':' && !r->quoted)
            r->state = VALUE;
        break;
    case VALUE:
        value_byte(r, c);
        break;
    }
}

void cal_read(cal_reader_t *r, const char *bytes, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        byte(r, bytes[i]);
        r->offset++;
    }
}

void cal_read_end(cal_reader_t *r)
{
    if (r->state == NEWLINE)
        r->state = r->resume;
    line_end(r);
    if (r->event_depth) {
        r->broken++;
        r->event_depth = 0;
    }
}

/* --- Writing --- */

size_t cal_line(char *out, size_t room, const char *name, const char *value, bool escape)
{
    char line[2 * VALUE_MAX + PROPERTY_MAX + 2];
    size_t n = (size_t)snprintf(line, sizeof line, "%s:", name);
    for (const char *v = value; *v && n + 2 < sizeof line; v++) {
        if (escape && strchr("\\;,", *v))
            line[n++] = '\\';
        line[n++] = *v;
    }
    /* Lines longer than 75 bytes are folded, between characters. */
    size_t written = 0, at = 0;
    while (at < n) {
        size_t take = whole(line + at, n - at > 75 - (at > 0) ? 75 - (at > 0) : n - at);
        if (written + take + 3 + (at > 0) > room)
            return 0;
        if (at)
            out[written++] = ' ';
        memcpy(out + written, line + at, take);
        written += take;
        out[written++] = '\r';
        out[written++] = '\n';
        at += take;
    }
    return written;
}

static const char *const replaced[] = {"SUMMARY", "DTSTART", "DTEND", "DURATION",
                                       "RRULE",   "COLOR",   "EXDATE"};

enum { HEAD, WHOLE, BODY, BREAK };

static void put(cal_rewrite_t *w, const char *bytes, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        if (w->out_size == sizeof w->out) {
            w->failed |= !w->put(w->context, w->out, w->out_size);
            w->out_size = 0;
        }
        w->out[w->out_size++] = bytes[i];
    }
}

/* The name of the line in w->head, in capitals. */
static void head_name(const cal_rewrite_t *w, char name[PROPERTY_MAX])
{
    size_t n = 0;
    for (; n < w->head_size && n < PROPERTY_MAX - 1 && !strchr(":;\r\n", w->head[n]); n++)
        name[n] = upper(w->head[n]);
    name[n] = 0;
}

/* BEGIN and END lines are kept whole, to follow the nesting and to find the end of the event. */
static void whole_line(cal_rewrite_t *w)
{
    char name[PROPERTY_MAX], value[16] = "";
    head_name(w, name);
    const char *colon = memchr(w->head, ':', w->head_size);
    size_t n = 0;
    for (const char *c = colon ? colon + 1 : w->head + w->head_size;
         c < w->head + w->head_size && n < sizeof value - 1 && !strchr("\r\n", *c); c++)
        value[n++] = *c;
    value[n] = 0;
    if (same(name, "BEGIN"))
        w->depth += w->depth < 250;
    if (same(name, "END")) {
        if (w->depth == 1 && same(value, "VEVENT"))
            put(w, w->lines, w->lines_size);
        w->depth -= w->depth > 0;
    }
    put(w, w->head, w->head_size);
}

static void decide(cal_rewrite_t *w)
{
    char name[PROPERTY_MAX];
    head_name(w, name);
    if (same(name, "BEGIN") || same(name, "END")) {
        w->state = WHOLE;
        return;
    }
    w->copy = true;
    for (int i = 0; i < 7; i++)
        if (w->replace >> i & 1 && w->depth == 1 && same(name, replaced[i]))
            w->copy = false;
    if (w->copy)
        put(w, w->head, w->head_size);
    w->state = BODY;
}

static void rewrite_byte(cal_rewrite_t *w, char c)
{
    if (w->state == BREAK) {
        if (c == ' ' || c == '\t') {
            w->state = BODY;
        } else {
            w->state = HEAD;
            w->head_size = 0;
        }
    }
    switch (w->state) {
    case HEAD:
        w->head[w->head_size++] = c;
        if (c == '\n') {
            put(w, w->head, w->head_size);
            w->state = BREAK;
        } else if (c == ':' || c == ';' || w->head_size == sizeof w->head) {
            decide(w);
        }
        return;
    case WHOLE:
        if (w->head_size == sizeof w->head) {
            put(w, w->head, w->head_size);
            w->head_size = 0;
            w->copy = true;
            w->state = BODY;
            break;
        }
        w->head[w->head_size++] = c;
        if (c == '\n') {
            whole_line(w);
            w->copy = true;
            w->state = BREAK;
        }
        return;
    }
    if (w->copy)
        put(w, &c, 1);
    if (c == '\n')
        w->state = BREAK;
}

void cal_rewrite(cal_rewrite_t *w, const char *bytes, size_t size)
{
    for (size_t i = 0; i < size; i++)
        rewrite_byte(w, bytes[i]);
}

bool cal_rewrite_end(cal_rewrite_t *w)
{
    /* END:VEVENT may be the last bytes of a file, without a line end. */
    if (w->state == WHOLE)
        whole_line(w);
    if (w->state == HEAD)
        put(w, w->head, w->head_size);
    if (w->out_size)
        w->failed |= !w->put(w->context, w->out, w->out_size);
    w->out_size = 0;
    return !w->failed;
}

int cal_swap(const cal_steps_t *steps, const char *made, const char *old)
{
    if (!steps->remove(old))
        return OLD_KEPT;
    for (int i = 0; i < 2; i++)
        if (steps->rename(made, old))
            return SWAPPED;
    return NEW_KEPT;
}
