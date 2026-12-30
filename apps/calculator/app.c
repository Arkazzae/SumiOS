/* A calculator that works like a paper tape. The line being typed is the whole state: it is parsed
 * again after every key, and the result below it follows. Enter moves the line up into the tape.
 * A number with a unit is converted as it is typed, and Tab lists the other units of its kind. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sumios.h"
#include "text.h"
#include "units.h"

enum {
    VERSION = 1,
    CHOSEN_VERSION = 1,
    LINE_MAX = 64,
    TAPE_MAX = 1024 - 2 - LINE_MAX, /* A saved value holds 1024 bytes. */
    DEPTH_MAX = 12,                 /* Brackets and powers inside each other. */
    LEFT = 12,
    RIGHT = 228,
    ROWS = 4,      /* Of the list of units. */
    OTHERS = 16,   /* The most units of one kind. */
    NAME_MAX = 48, /* Bytes of the name of a unit. */
};

/* Of the result, from the largest down, without a unit and with one. */
static const uint8_t SIZES[2][4] = {{48, 40, 34, 30}, {44, 38, 33, 30}};

static const char KEYWORDS[] = "to in na в en a";

typedef struct {
    uint8_t version;
    char line[LINE_MAX + 1];
    char tape[TAPE_MAX]; /* Finished lines, oldest first, each ending with a zero. */
} saved_t;

/* For each kind the unit somebody chose for results, plus 1. 0 when nobody did. */
typedef struct {
    uint8_t version;
    uint8_t units[KINDS];
} chosen_t;

typedef struct {
    saved_t saved;
    chosen_t chosen;
    int used;                /* Bytes of the tape. */
    int back;                /* How far Up went back in the tape, 0 for the line being typed. */
    char kept[LINE_MAX + 1]; /* The line being typed while Up shows an earlier one. */
    const char *error;
    int edge; /* Left of it there is only the background. */
    bool changed;
    bool listing; /* The list of units is open. */
    int row, top; /* In it: the chosen one and the first shown. */
} calc_t;

static int min(int a, int b)
{
    return a < b ? a : b;
}

static bool among(char ch, const char *set)
{
    return ch && strchr(set, ch);
}

/* Letters with accents and Russian ones count as letters, as all of UTF-8 above ASCII does. */
static bool letter(char ch)
{
    return (unsigned char)ch >= 0x80 || ((ch | 32) >= 'a' && (ch | 32) <= 'z');
}

/* For Cyrillic and the Latin letters of Europe: capitals in Latin Extended-A come before their
 * small letter, at even code points in some runs and at odd ones in others. Those of French and
 * Spanish also lose their accents, as people leave them out. */
static uint32_t lower(uint32_t ch)
{
    if (ch >= 'A' && ch <= 'Z')
        return ch + 32;
    if (ch >= 0xC0 && ch <= 0xFF && ch != 0xDF)
        return (unsigned char)"aaaaaaaceeeeiiiidnooooo*ouuuuypy"[ch & 31];
    if (ch >= 0x400 && ch < 0x430)
        return ch + (ch < 0x410 ? 80 : 32);
    bool odd = (ch >= 0x139 && ch <= 0x148) || (ch >= 0x179 && ch <= 0x17E);
    if (ch >= 0x100 && ch <= 0x17E && ch != 0x138 && ch != 0x149 && ch != 0x178 &&
        (ch % 2 == 1) == odd)
        return ch + 1;
    return ch;
}

/* --- Reading a line --- */

typedef enum { COMPLETE, SHORT, NO_UNIT, WRONG } status_t; /* NO_UNIT is short of a unit. */

typedef struct {
    const char *at;
    int depth;
    status_t status;
    bool percent;   /* The last operand ended with %. */
    bool zero;      /* Something was divided by zero. */
    bool cold;      /* A temperature below absolute zero. */
    int unit;       /* Of the first number, -1 when it has none. */
    int target;     /* Of the result. */
    const char *to; /* Where "to km" starts in the line, NULL when the line does not say. */
    double base;    /* The result in the unit its kind is counted in. */
} parser_t;

static double fail(parser_t *p, status_t why)
{
    if (p->status == COMPLETE)
        p->status = why;
    p->at = "";
    return 0;
}

static double sum(parser_t *p);

static double operand(parser_t *p)
{
    double v = 0;
    if (*p->at == '(') {
        p->at++;
        if (++p->depth > DEPTH_MAX)
            return fail(p, WRONG);
        v = sum(p);
        p->depth--;
        /* A bracket that is still open closes at the end of the line. */
        if (*p->at == ')')
            p->at++;
    } else {
        /* Only at a digit, because strtod also reads words such as inf. */
        char *end = (char *)p->at;
        if (among(*p->at, "0123456789."))
            v = strtod(p->at, &end);
        if (end == p->at)
            return fail(p, !*p->at || !strcmp(p->at, ".") ? SHORT : WRONG);
        p->at = end;
    }
    p->percent = false;
    for (; *p->at == '%'; p->at++) {
        v /= 100;
        p->percent = true;
    }
    return v;
}

static double power(parser_t *p)
{
    bool negative = false;
    for (; *p->at == '-'; p->at++)
        negative = !negative;
    double v = operand(p);
    if (*p->at == '^') {
        p->at++;
        if (++p->depth > DEPTH_MAX)
            return fail(p, WRONG);
        v = pow(v, power(p));
        p->depth--;
        p->percent = false;
    }
    return negative ? -v : v;
}

static double product(parser_t *p)
{
    double v = power(p);
    while (*p->at == '*' || *p->at == '/') {
        char op = *p->at++;
        double right = power(p);
        p->zero |= op == '/' && right == 0;
        v = op == '*' ? v * right : v / right;
        p->percent = false;
    }
    return v;
}

static double sum(parser_t *p)
{
    double v = product(p);
    while (*p->at == '+' || *p->at == '-') {
        char op = *p->at++;
        double right = product(p);
        if (p->percent) {
            right *= v; /* 200 + 10% is 220. */
            p->percent = false;
        }
        v = op == '+' ? v + right : v - right;
    }
    return v;
}

/* --- Units --- */

/* Letters, then also digits and slashes, as in m2 and km/h. */
static size_t word_length(const char *s)
{
    size_t n = 0;
    if (letter(*s))
        while (letter(s[n]) || among(s[n], "0123456789/"))
            n++;
    return n;
}

static const char *next_name(const char *names)
{
    const char *space = strchr(names, ' ');
    return space ? space + 1 : NULL;
}

enum { DIFFERENT, START, CASE, SAME };

/* How a word compares with a name, which ends at a space. START: the word is shorter. */
static int compare(const char *word, size_t n, const char *name)
{
    name += (unsigned char)*name < ' '; /* FR, ES or DE */
    const char *end = word + n, *name_end = name + strcspn(name, " "), *at = name;
    bool same = n <= (size_t)(name_end - name) && !memcmp(word, name, n);
    while (word < end) {
        if (at == name_end || lower(gfx_utf8(&word, end)) != lower(gfx_utf8(&at, name_end)))
            return DIFFERENT;
    }
    return at < name_end ? START : same ? SAME : CASE;
}

static bool speaks(const char *language)
{
    return !strcmp(os_language(), language);
}

/* The name written into the line, up to a space. `n` gets its length. */
static const char *symbol_of(int unit, int *n)
{
    const unit_t *u = &UNITS[unit];
    const char *name = u->ru && speaks("ru") ? u->ru : u->names;
    const char *own = speaks("fr")   ? strchr(name, *FR)
                      : speaks("es") ? strchr(name, *ES)
                      : speaks("de") ? strchr(name, *DE)
                                     : NULL;
    name = own ? own + 1 : name;
    *n = (int)strcspn(name, " ");
    return name;
}

/* The unit of `kind` called `word`, or of any kind for -1. A name written the same way wins over
 * one that differs in case, which tells MB from Mb. `start` tells whether a name begins with it. */
static int find_unit(const char *word, size_t n, int kind, bool *start)
{
    int found = -1, best = START;
    for (int u = 0; u < UNIT_COUNT; u++) {
        if (kind >= 0 && UNITS[u].kind != kind)
            continue;
        for (int ru = 0; ru < 2; ru++) {
            const char *names = ru ? UNITS[u].ru : UNITS[u].names;
            for (; names; names = next_name(names)) {
                int how = compare(word, n, names);
                *start |= how == START;
                if (how > best) {
                    best = how;
                    found = u;
                }
            }
        }
    }
    return found;
}

/* The name of a unit after one space. Returns the unit, or -1. */
static int read_unit(parser_t *p, int kind)
{
    const char *word = p->at + (*p->at == ' ');
    size_t n = word_length(word);
    bool start = false;
    int unit = n ? find_unit(word, n, kind, &start) : -1;
    if (unit < 0) {
        fail(p, (start || !n) && !word[n] ? NO_UNIT : WRONG);
        return -1;
    }
    p->at = word + n;
    return unit;
}

/* "to km", "in km", "na km", "в км", "en km" or "a km" after a unit. False when no word follows. */
static bool target(parser_t *p)
{
    const char *word = p->at + (*p->at == ' ');
    size_t n = word_length(word);
    bool start = false, found = false;
    if (!n)
        return false;
    for (const char *names = KEYWORDS; names; names = next_name(names)) {
        int how = compare(word, n, names);
        start |= how == START;
        found |= how >= CASE;
    }
    if (!found) {
        fail(p, start && !word[n] ? NO_UNIT : WRONG);
        return true;
    }
    p->to = p->at;
    p->at = word + n;
    p->target = read_unit(p, UNITS[p->unit].kind);
    return true;
}

/* What follows the first number: its unit, more numbers with units as in 5 ft 11 in, and maybe
 * the unit of the result. A number without a unit has the one before it. Returns the sum in the
 * unit its kind is counted in. */
static double measure(parser_t *p, double v)
{
    int unit = read_unit(p, -1);
    if (unit < 0)
        return 0;
    p->unit = unit;
    double base = v * UNITS[unit].size + UNITS[unit].zero;
    for (;;) {
        if (!*p->at || target(p))
            return base;
        char op = *p->at;
        if (op == ' ' && !p->at[1])
            return fail(p, SHORT);
        if (UNITS[unit].kind == TEMPERATURE)
            return fail(p, WRONG);
        if (op != '+' && op != '-' && (op != ' ' || !among(p->at[1], "0123456789.(")))
            return fail(p, WRONG);
        p->at++;
        v = sum(p);
        if (p->percent) /* Of what comes before, as in 200 km + 10%. */
            v *= base / UNITS[unit].size;
        else if (*p->at && (unit = read_unit(p, UNITS[unit].kind)) < 0)
            return 0;
        base += (op == '-' ? -v : v) * UNITS[unit].size;
    }
}

/* The unit for a result when the line does not say: the one chosen last time for its kind, or
 * one of the other group, in which the number is at least 1 but as small as it can be. */
static int chosen(const calc_t *c, int from, double base)
{
    const unit_t *f = &UNITS[from];
    int kept = c->chosen.units[f->kind] - 1;
    if (kept >= 0 && kept != from)
        return kept;
    int own = f->group & ~RARE;
    int group = own == OTHER    ? (strcmp(os_language(), "en") ? METRIC : US)
                : own == METRIC ? US
                                : METRIC;
    int best = -1;
    double best_v = 0;
    for (int pass = 0; pass < 2 && best < 0; pass++) {
        for (int u = 0; u < UNIT_COUNT; u++) {
            if (UNITS[u].kind != f->kind || u == from || UNITS[u].group & RARE ||
                (!pass && UNITS[u].group != group))
                continue;
            double v = fabs((base - UNITS[u].zero) / UNITS[u].size);
            if (best < 0 || (v >= 1 ? best_v < 1 || v < best_v : best_v < 1 && v > best_v)) {
                best = u;
                best_v = v;
            }
        }
    }
    return best;
}

/* To 12 significant digits, so that 0.1 + 0.2 is 0.3. */
static double rounded(double v)
{
    char text[32];
    snprintf(text, sizeof text, "%.11e", v);
    v = strtod(text, NULL);
    return v == 0 ? 0 : v; /* No minus zero. */
}

static double in_unit(double base, int unit)
{
    return rounded((base - UNITS[unit].zero) / UNITS[unit].size);
}

static double evaluate(const calc_t *c, const char *line, parser_t *p)
{
    *p = (parser_t){.at = line, .unit = -1, .target = -1};
    double v = sum(p);
    if (*p->at)
        v = measure(p, v);
    if (*p->at)
        fail(p, WRONG);
    if (p->unit < 0 || p->status != COMPLETE)
        return rounded(v);
    /* A zero that is not 0 leaves a hair, as in -40 °F to °C, unless the sum is rounded first. */
    bool temperature = UNITS[p->unit].kind == TEMPERATURE;
    p->base = v = temperature ? rounded(v) : v;
    p->cold = temperature && v < 0;
    if (p->target < 0)
        p->target = chosen(c, p->unit, v);
    return in_unit(v, p->target);
}

/* False when the line is not complete or has no number as its result. `unit` is the one of the
 * result, -1 for a plain number. */
static bool value(const calc_t *c, const char *line, double *v, int *unit)
{
    parser_t p;
    *v = evaluate(c, line, &p);
    *unit = p.target;
    return p.status == COMPLETE && isfinite(*v) && !p.cold;
}

/* How the unit is called after the number `v`. */
static void unit_name(char out[NAME_MAX], int unit, double v)
{
    const unit_t *u = &UNITS[unit];
    v = fabs(v);
    if (v < 2 && speaks("fr")) /* "1,5 mile" is singular, "2,5 miles" is not. */
        v = 1;
    int n;
    const char *name = symbol_of(unit, &n);
    if (!u->word)
        snprintf(out, NAME_MAX, "%.*s", n, name);
    else if (v != floor(v) || !isfinite(v))
        snprintf(out, NAME_MAX, "%s", text_in(os_language(), (text_t)u->part));
    else /* Plural forms look at the last two digits, and at whether it is 1. */
        u->word(os_language(), out, NAME_MAX, v < 1e6 ? (int)v : 1000000 + (int)fmod(v, 100));
}

/* The units of the same kind as `from`, without it. Returns how many. */
static int others(int from, uint8_t units[OTHERS])
{
    int n = 0;
    for (int u = 0; u < UNIT_COUNT && n < OTHERS; u++) {
        if (UNITS[u].kind == UNITS[from].kind && u != from)
            units[n++] = (uint8_t)u;
    }
    return n;
}

/* Plain text that the parser reads back: 1.5E-7. */
static void plain(char out[32], double v, int digits)
{
    int size = snprintf(out, 32, "%.*g", digits, v); /* At most 19: -1.23456789012e-300. */
    char *e = memchr(out, 'e', (size_t)size);
    if (e)
        snprintf(e, 32 - (size_t)(e - out), "E%d", (int)strtol(e + 1, NULL, 10));
}

/* For the screen: a real minus, and a gap between groups of thousands from five digits up. */
static void pretty(char out[48], const char *text)
{
    size_t n = 0, left = strspn(text + (*text == '-'), "0123456789"); /* Digits before the point. */
    bool group = left >= 5;
    for (const char *c = text; *c; c++) {
        if (*c == '-') {
            memcpy(out + n, "−", 3);
            n += 3;
            continue;
        }
        out[n++] = *c;
        if (*c < '0' || *c > '9' || !left)
            left = 0;
        else if (--left && group && left % 3 == 0)
            out[n++] = ' ';
    }
    out[n] = 0;
}

/* --- The tape --- */

/* The line `back` places up, 1 is the last one finished. NULL when there is none. */
static const char *entry(const calc_t *c, int back)
{
    int count = 0;
    for (int i = 0; i < c->used; i++)
        count += !c->saved.tape[i];
    if (back < 1 || back > count)
        return NULL;
    const char *line = c->saved.tape;
    for (int i = count - back; i > 0; i--)
        line += strlen(line) + 1;
    return line;
}

static void append(calc_t *c, const char *line)
{
    int n = (int)strlen(line) + 1;
    while (c->used + n > TAPE_MAX) {
        int first = (int)strlen(c->saved.tape) + 1;
        memmove(c->saved.tape, c->saved.tape + first, (size_t)(c->used - first));
        c->used -= first;
    }
    memcpy(c->saved.tape + c->used, line, (size_t)n);
    c->used += n;
}

/* Every line on the tape has to read as complete, or none of it is kept. */
static int tape_size(const calc_t *c, size_t loaded)
{
    const saved_t *saved = &c->saved;
    if (loaded < offsetof(saved_t, tape) || loaded > sizeof *saved || saved->version != VERSION ||
        !memchr(saved->line, 0, sizeof saved->line))
        return -1;
    int used = (int)(loaded - offsetof(saved_t, tape));
    for (int i = 0; i < used;) {
        const char *line = saved->tape + i, *end = memchr(line, 0, (size_t)(used - i));
        double v;
        int unit;
        if (!end || end == line || end - line > LINE_MAX || !value(c, line, &v, &unit))
            return -1;
        i += (int)(end - line) + 1;
    }
    return used;
}

/* --- Typing --- */

static status_t status(const calc_t *c, const char *line)
{
    parser_t p;
    evaluate(c, line, &p);
    return p.status;
}

/* Plus and minus go on in the unit of the answer, other operators and temperatures with the
 * number alone. */
static void start_from_answer(calc_t *c, char op)
{
    double v;
    int unit;
    const char *last = entry(c, 1);
    char *line = c->saved.line, digits[32];
    if (!last || !value(c, last, &v, &unit))
        return;
    plain(digits, v, 12);
    int n = snprintf(line, sizeof c->saved.line, v < 0 ? "(%s)" : "%s", digits);
    if (unit >= 0 && (op == '+' || op == '-') && UNITS[unit].kind != TEMPERATURE) {
        int length;
        const char *name = symbol_of(unit, &length);
        snprintf(line + n, sizeof c->saved.line - (size_t)n, " %.*s", length, name);
    }
}

/* Writes `text` at `n`, after a space if asked. True if the line can still become complete. */
static bool put(calc_t *c, size_t n, bool space, const char *text, size_t size)
{
    char *line = c->saved.line;
    if (n + space + size > LINE_MAX)
        return false;
    if (space)
        line[n] = ' ';
    memcpy(line + n + space, text, size);
    line[n + space + size] = 0;
    return status(c, line) != WRONG;
}

/* Takes what was typed only if the line can still become complete. Another operator replaces the
 * last one, and a space goes between a number and its unit. */
static bool type(calc_t *c, const char *text, size_t size)
{
    char *line = c->saved.line, ch = text[0], before[LINE_MAX + 1];
    bool op = size == 1 && among(ch, "+-*/^%");
    if (!*line && op)
        start_from_answer(c, ch);
    memcpy(before, line, sizeof before);
    size_t n = strlen(line);
    if (op && n && line[n - 1] == ' ')
        n--;
    char last = n ? line[n - 1] : 0;
    if (put(c, n, letter(ch) && among(last, "0123456789.)%"), text, size) ||
        (among(ch, "0123456789") && letter(last) && put(c, n, true, text, size)) ||
        (among(ch, "+*/^") && among(last, "+-*/^") && put(c, n - 1, false, text, size)))
        return true;
    memcpy(line, before, sizeof before);
    return false;
}

static void erase(char *line)
{
    size_t n = strlen(line);
    while (n && (line[n - 1] & 0xC0) == 0x80)
        n--;
    if (n)
        n--;
    line[n] = 0;
    /* What is left of a number like 1.5E-7 has to stay a number, and a unit takes its space. */
    while (n && (line[n - 1] == ' ' ||
                 (line[n - 1] == 'E' && n > 1 && among(line[n - 2], "0123456789.")) ||
                 (line[n - 1] == '-' && n > 1 && line[n - 2] == 'E')))
        line[--n] = 0;
}

static void finish(calc_t *c)
{
    parser_t p;
    char *line = c->saved.line;
    if (!*line)
        return;
    double v = evaluate(c, line, &p);
    if (p.status == NO_UNIT)
        c->error = text_in(os_language(), TEXT_MISSING_UNIT);
    else if (p.status != COMPLETE)
        c->error = text_in(os_language(), TEXT_MISSING_NUMBER);
    else if (p.zero)
        c->error = text_in(os_language(), TEXT_DIVISION_BY_ZERO);
    else if (isnan(v))
        c->error = text_in(os_language(), TEXT_NOT_REAL);
    else if (!isfinite(v))
        c->error = text_in(os_language(), TEXT_TOO_LARGE);
    else if (p.cold)
        c->error = text_in(os_language(), TEXT_BELOW_ABSOLUTE_ZERO);
    else {
        /* The tape keeps the unit of the result, so that the line means the same later. */
        size_t n = strlen(line);
        int length = 0;
        const char *name = p.unit < 0 ? NULL : symbol_of(p.target, &length);
        if (name && !p.to && n + 4 + (size_t)length <= LINE_MAX)
            snprintf(line + n, sizeof c->saved.line - n, " %s %.*s",
                     speaks("ru")                   ? "в"
                     : speaks("de")                 ? "in"
                     : speaks("pl")                 ? "na"
                     : speaks("fr") || speaks("es") ? "en"
                                                    : "to",
                     length, name);
        append(c, line);
        line[0] = 0;
    }
}

static void recall(calc_t *c, int back)
{
    const char *line = entry(c, back);
    if (back < 0 || (back && !line))
        return;
    if (!c->back)
        memcpy(c->kept, c->saved.line, sizeof c->kept);
    memcpy(c->saved.line, back ? line : c->kept, strlen(back ? line : c->kept) + 1);
    c->back = back;
}

/* What a key adds to the line. Returns how many bytes, 0 for none. */
static size_t typed(const os_key_t *key, char out[3])
{
    switch (key->code) {
    case ',':
        out[0] = '.';
        return 1;
    case 'x':
    case 0xD7:  /* × */
    case 0x445: /* The Cyrillic х, which looks the same. No unit has it. */
        out[0] = '*';
        return 1;
    case 0xF7: /* ÷ */
        out[0] = '/';
        return 1;
    default: {
        size_t n = os_key_text(key, out);
        return n > 1 || (n && (letter(out[0]) || among(out[0], "0123456789.+-*/^%() "))) ? n : 0;
    }
    }
}

/* --- The list of units --- */

static void open_list(calc_t *c)
{
    parser_t p;
    uint8_t units[OTHERS];
    double v = evaluate(c, c->saved.line, &p);
    if (p.status != COMPLETE || p.unit < 0 || !isfinite(v) || p.cold)
        return;
    int count = others(p.unit, units);
    c->row = 0;
    for (int i = 0; i < count; i++) {
        if (units[i] == p.target)
            c->row = i;
    }
    c->top = count > ROWS ? min(c->row, count - ROWS) : 0;
    c->listing = true;
}

/* Remembers the unit for its kind. A unit named in the line gives way to it. */
static void pick(calc_t *c, int unit)
{
    parser_t p;
    evaluate(c, c->saved.line, &p);
    c->chosen.units[UNITS[unit].kind] = (uint8_t)(unit + 1);
    if (p.to)
        c->saved.line[p.to - c->saved.line] = 0;
}

static void list_key(calc_t *c, unsigned code)
{
    parser_t p;
    uint8_t units[OTHERS];
    evaluate(c, c->saved.line, &p);
    int count = others(p.unit, units);
    if (code == OS_KEY_UP && c->row > 0)
        c->row--;
    else if (code == OS_KEY_DOWN && c->row < count - 1)
        c->row++;
    else if (code == OS_KEY_ENTER)
        pick(c, units[c->row]);
    if (code == OS_KEY_ENTER || code == OS_KEY_ESC || code == OS_KEY_TAB)
        c->listing = false;
    c->top = c->row < c->top ? c->row : c->row >= c->top + ROWS ? c->row - ROWS + 1 : c->top;
    c->changed = true;
}

/* --- Drawing --- */

static const char *symbol(char op)
{
    switch (op) {
    case '*':
        return " × ";
    case '/':
        return " ÷ ";
    case '-':
        return " − ";
    case '+':
        return " + ";
    default:
        return "^";
    }
}

/* 1.5E-7 is a number, not a unit. */
static bool exponent(const char *line, const char *at)
{
    return *at == 'E' && at > line && among(at[-1], "0123456789.");
}

static bool binary(const char *line, const char *at)
{
    bool after_word = at > line && letter(at[-1]) && !exponent(line, at - 1);
    if (*at == '-')
        return at > line && (among(at[-1], "0123456789.)%") || after_word);
    if (*at == '/')
        return !after_word; /* km/h is one word. */
    return among(*at, "+*/^");
}

/* The piece of the line that ends at `end`: an operator with its spaces, a word with the space
 * before it, or what stands between them. Returns its length in `out`. */
static size_t piece(const char *line, const char *end, const char **start, char *out)
{
    const char *at = end - 1;
    if (binary(line, at)) {
        *start = at;
        strcpy(out, symbol(*at));
        return strlen(out) - (!*end && out[strlen(out) - 1] == ' '); /* Nothing after the end. */
    }
    while (at > line && *at != ' ' && !binary(line, at - 1))
        at--;
    *start = at;
    size_t n = 0;
    for (; at < end; at++) {
        memcpy(out + n, *at == '-' ? "−" : at, *at == '-' ? 3 : 1);
        n += *at == '-' ? 3 : 1;
    }
    return n;
}

/* Right-aligned, operators and units in their own colour. A line that is too long loses its
 * start, which stays right of `from`. Returns where it starts. */
static int expression(gfx_surface_t *s, int y, const char *line, os_font_t font, int from,
                      uint16_t ink, uint16_t op_ink)
{
    gfx_style_t style = {os_font(font), GFX_LEFT, 0, {ink, 255}};
    const char *end = line + strlen(line), *start;
    char text[LINE_MAX * 3 + 1];
    int total = 0, ellipsis = gfx_text_width(style.font, "…", 3, 0);
    for (const char *at = end; at > line; at = start)
        total += gfx_text_width(style.font, text, piece(line, at, &start, text), 0);
    int left = total > RIGHT - from ? from + ellipsis : from, x = RIGHT;
    for (const char *at = end; at > line; at = start) {
        size_t n = piece(line, at, &start, text);
        const char *shown = text;
        while (x - gfx_text_width(style.font, shown, n, 0) < left) {
            const char *next = shown;
            gfx_utf8(&next, shown + n);
            n -= (size_t)(next - shown);
            shown = next;
        }
        if (shown != text && binary(line, start))
            n = 0;
        bool word = letter(start[*start == ' ']);
        style.ink.value = binary(line, start) || word ? op_ink : ink;
        x -= gfx_text(s, x - gfx_text_width(style.font, shown, n, 0), y, shown, n, &style);
        if (shown != text) {
            style.ink.value = ink;
            return x - gfx_text(s, x - ellipsis, y, "…", 3, &style);
        }
    }
    return x;
}

/* Groups of digits have a thin gap between them. Below 30 px it is set as text. Returns the width
 * in 1/256 px, and measures only when `s` is NULL. */
static gfx_fx_t number(gfx_surface_t *s, gfx_fx_t x, int y, const char *text, int size,
                       uint16_t ink)
{
    gfx_style_t style = {os_font(OS_FONT_14), GFX_LEFT, 0, {ink, 255}};
    gfx_number_style_t big = {GFX_FX(size), GFX_LEFT, false, {ink, 255}};
    gfx_fx_t start = x, gap = size < 30 ? GFX_FX(2) : GFX_FX(size) / 9;
    for (const char *run = text;;) {
        char piece[48];
        size_t n = strcspn(run, " ");
        memcpy(piece, run, n);
        piece[n] = 0;
        if (size < 30) {
            int w = gfx_text_width(style.font, piece, n, 0);
            if (s)
                gfx_text(s, x >> 8, y, piece, n, &style);
            x += GFX_FX(w);
        } else {
            x += s ? gfx_number(s, x, GFX_FX(y), piece, &big)
                   : gfx_number_width(piece, big.size, false);
        }
        if (!run[n])
            return x - start;
        run += n + 1;
        x += gap;
    }
}

/* Right-aligned at `right`, cut to `width`. Returns how wide it is. */
static int label(gfx_surface_t *s, int right, int y, const char *text, os_font_t font, int width,
                 uint16_t ink)
{
    gfx_style_t style = {os_font(font), GFX_LEFT, 0, {ink, 255}};
    int w = min(gfx_text_width(style.font, text, strlen(text), 0), width);
    gfx_text_ellipsis(s, right - w, y, text, strlen(text), w, &style);
    return w;
}

/* As large as it fits: smaller type first, then fewer digits, which can mean E notation. The unit
 * stands after it. Returns where it starts. */
static int result(gfx_surface_t *s, double v, int unit, uint16_t ink)
{
    char text[32], shown[48], called[NAME_MAX];
    int right = RIGHT + 1, y = 118;
    if (unit >= 0) {
        unit_name(called, unit, v);
        /* Long names, such as uncji płynu US, are set smaller to leave room for the number. */
        bool long_name = gfx_text_width(os_font(OS_FONT_19_BOLD), called, strlen(called), 0) > 96;
        right =
            RIGHT -
            label(s, RIGHT, 116, called, long_name ? OS_FONT_15_BOLD : OS_FONT_19_BOLD, 120, ink) -
            7;
        y = 116;
    }
    for (int digits = 12; digits > 0; digits--) {
        plain(text, v, digits);
        pretty(shown, text);
        for (int i = digits < 12 ? 3 : 0; i < 4; i++) {
            gfx_fx_t w = number(NULL, 0, 0, shown, SIZES[unit >= 0][i], ink);
            if (w <= GFX_FX(right - LEFT)) {
                number(s, GFX_FX(right) - w, y, shown, SIZES[unit >= 0][i], ink);
                return right - (w >> 8);
            }
        }
    }
    return LEFT;
}

/* The value of the longest start of the line that is complete. */
static double last_complete(const calc_t *c, int *unit)
{
    char line[LINE_MAX + 1];
    double v;
    memcpy(line, c->saved.line, sizeof line);
    for (size_t n = strlen(line); n > 0; line[--n] = 0) {
        if (value(c, line, &v, unit))
            return v;
    }
    const char *last = entry(c, 1);
    if (last && value(c, last, &v, unit))
        return v;
    *unit = -1;
    return 0;
}

/* The line on top, the other units of its kind below, each with the number in it. */
static void draw_list(const calc_t *c, gfx_surface_t *s)
{
    const uint16_t ground = gfx_rgb(0x0F, 0x3A, 0x2C), dim = gfx_rgb(0x7F, 0xAE, 0x98);
    const uint16_t ink = gfx_rgb(0xA9, 0xD2, 0xBE), op = gfx_rgb(0xF2, 0xB4, 0x5A);
    const uint16_t hero = gfx_rgb(0xD4, 0xF5, 0x6A), light = gfx_rgb(0xD9, 0xF0, 0xE4);
    const gfx_font_t *font = os_font(OS_FONT_15), *bold = os_font(OS_FONT_15_BOLD);
    parser_t p;
    uint8_t units[OTHERS];
    evaluate(c, c->saved.line, &p);
    int count = others(p.unit, units);
    gfx_clear(s, ground);
    const char *kind = text_in(os_language(), (text_t)KIND_NAMES[UNITS[p.unit].kind]);
    gfx_style_t style = {os_font(OS_FONT_14), GFX_LEFT, 0, {dim, 255}};
    int w = gfx_text_ellipsis(s, LEFT, 24, kind, strlen(kind), 100, &style);
    expression(s, 24, c->saved.line, OS_FONT_19_BOLD, LEFT + w + 8, ink, op);
    for (int i = 0; i < ROWS && c->top + i < count; i++) {
        int unit = units[c->top + i], y = 34 + 25 * i;
        bool on = c->top + i == c->row;
        double v = in_unit(p.base, unit);
        char called[NAME_MAX], text[32], shown[48];
        if (on)
            gfx_round(s, &(gfx_round_t){GFX_FX(4), GFX_FX(y), GFX_FX(232), GFX_FX(24), GFX_FX(9)},
                      (gfx_ink_t){hero, 255});
        unit_name(called, unit, v);
        int x = RIGHT - gfx_text_width(font, called, strlen(called), 0);
        x = x > 170 ? 170 : x;
        style = (gfx_style_t){font, GFX_LEFT, 0, {on ? ground : op, 255}};
        gfx_text(s, x, y + 17, called, strlen(called), &style);
        for (int digits = 12; digits > 0; digits--) {
            plain(text, v, digits);
            snprintf(shown, sizeof shown, "%s%s", v < 0 ? "−" : "", text + (v < 0));
            if (gfx_text_width(bold, shown, strlen(shown), 0) <= x - 8 - LEFT)
                break;
        }
        if (!isfinite(v))
            snprintf(shown, sizeof shown, "%s", text_in(os_language(), TEXT_TOO_LARGE));
        style = (gfx_style_t){bold, GFX_RIGHT, 0, {on ? ground : light, 255}};
        gfx_text(s, x - 8, y + 17, shown, strlen(shown), &style);
    }
}

static void open(void *app, int64_t now)
{
    calc_t *c = app;
    (void)now;
    size_t size = os_load("units", &c->chosen, sizeof c->chosen);
    bool fresh = size != sizeof c->chosen || c->chosen.version != CHOSEN_VERSION;
    for (int kind = 0; kind < KINDS; kind++) {
        int unit = c->chosen.units[kind] - 1;
        fresh |= unit >= UNIT_COUNT || (unit >= 0 && UNITS[unit].kind != kind);
    }
    if (fresh)
        memset(&c->chosen, 0, sizeof c->chosen);
    size = os_load("tape", &c->saved, sizeof c->saved);
    c->used = tape_size(c, size);
    if (c->used < 0 || status(c, c->saved.line) == WRONG) {
        memset(&c->saved, 0, sizeof c->saved);
        c->used = 0;
    }
    c->changed = true;
    os_typing(true);
}

static void close(void *app)
{
    calc_t *c = app;
    c->saved.version = VERSION;
    c->chosen.version = CHOSEN_VERSION;
    os_save("tape", &c->saved, offsetof(saved_t, tape) + (size_t)c->used);
    os_save("units", &c->chosen, sizeof c->chosen);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    calc_t *c = app;
    (void)now;
    if (key->kind == OS_RELEASE)
        return true;
    if (c->listing) {
        list_key(c, key->code);
        return true;
    }
    char *line = c->saved.line, text[3];
    const char *error = c->error;
    char before[LINE_MAX + 1];
    memcpy(before, line, sizeof before);
    c->error = NULL;
    switch (key->code) {
    case OS_KEY_ESC:
        if (!*line && !error)
            return false;
        line[0] = 0;
        c->back = 0;
        break;
    case OS_KEY_ENTER:
    case '=':
        finish(c);
        c->back = 0;
        break;
    case OS_KEY_BACKSPACE:
        erase(line);
        c->back = 0;
        break;
    case OS_KEY_UP:
    case OS_KEY_DOWN:
        recall(c, c->back + (key->code == OS_KEY_UP ? 1 : -1));
        break;
    case OS_KEY_TAB:
        c->error = error;
        open_list(c);
        c->changed |= c->listing;
        return true;
    default: {
        size_t n = typed(key, text);
        c->error = error;
        if (!n)
            return false;
        if (type(c, text, n)) {
            c->back = 0;
            c->error = NULL;
        }
    }
    }
    c->changed |= c->error != error || strcmp(before, line);
    return true;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    const uint16_t ground = gfx_rgb(0x0F, 0x3A, 0x2C), dim = gfx_rgb(0x7F, 0xAE, 0x98);
    const uint16_t ink = gfx_rgb(0xA9, 0xD2, 0xBE), op = gfx_rgb(0xF2, 0xB4, 0x5A);
    const uint16_t hero = gfx_rgb(0xD4, 0xF5, 0x6A);
    calc_t *c = app;
    (void)now;
    if (!c->changed)
        return OS_NEVER;
    c->changed = false;
    if (c->listing) {
        draw_list(c, s);
        c->edge = 0;
        return OS_NEVER;
    }
    /* Everything is right-aligned, so only the columns from the leftmost text on can change. */
    gfx_rect(s, c->edge, 0, GFX_W - c->edge, GFX_ROWS, (gfx_ink_t){ground, 255});

    const char *earlier = entry(c, c->back + 1);
    int edge = RIGHT, unit;
    double v;
    if (earlier && value(c, earlier, &v, &unit)) {
        char text[32], shown[48], called[NAME_MAX];
        plain(text, v, 12);
        pretty(shown, text);
        edge = expression(s, 20, earlier, OS_FONT_14, LEFT, dim, op);
        int right = RIGHT, w = number(NULL, 0, 0, shown, 14, dim) >> 8;
        if (unit >= 0) {
            unit_name(called, unit, v);
            right -= label(s, RIGHT, 38, called, OS_FONT_14, RIGHT - LEFT - w - 4, dim) + 4;
        }
        number(s, GFX_FX(right - w), 38, shown, 14, dim);
        edge = min(edge, right - w);
    }
    edge = min(edge, expression(s, 68, c->saved.line, OS_FONT_19_BOLD, LEFT, ink, op));
    if (c->error) {
        edge = min(edge, RIGHT - label(s, RIGHT, 112, c->error, OS_FONT_19_BOLD, RIGHT - LEFT, op));
    } else {
        /* Dim while the line does not end yet. After Enter the last result stays as it was. */
        bool whole = value(c, c->saved.line, &v, &unit);
        bool bright = whole || (!c->saved.line[0] && entry(c, 1));
        if (!whole)
            v = last_complete(c, &unit);
        edge = min(edge, result(s, v, unit, bright ? hero : dim));
    }
    c->edge = edge > 4 ? edge - 4 : 0;
    return OS_NEVER;
}

const os_app_t app_calculator = {SUMIOS_API, sizeof(calc_t), open, close, key, draw};
