/* A calculator that works like a paper tape. The line being typed is the whole state: it is parsed
 * again after every key, and the result below it follows. Enter moves the line up into the tape. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cardos.h"

enum {
    VERSION = 1,
    LINE_MAX = 64,
    TAPE_MAX = 1024 - 2 - LINE_MAX, /* A saved value holds 1024 bytes. */
    DEPTH_MAX = 12,                 /* Brackets and powers inside each other. */
    LEFT = 12,
    RIGHT = 228,
};

/* Of the result, from the largest down. */
static const uint8_t SIZES[] = {48, 40, 34, 30};

typedef struct {
    uint8_t version;
    char line[LINE_MAX + 1];
    char tape[TAPE_MAX]; /* Finished lines, oldest first, each ending with a zero. */
} saved_t;

typedef struct {
    saved_t saved;
    int used;                /* Bytes of the tape. */
    int back;                /* How far Up went back in the tape, 0 for the line being typed. */
    char kept[LINE_MAX + 1]; /* The line being typed while Up shows an earlier one. */
    const char *error;
    int edge; /* Left of it there is only the background. */
    bool changed;
} calc_t;

static int min(int a, int b)
{
    return a < b ? a : b;
}

/* --- Reading a line --- */

typedef enum { COMPLETE, SHORT, WRONG } status_t;

typedef struct {
    const char *at;
    int depth;
    status_t status;
    bool percent; /* The last operand ended with %. */
    bool zero;    /* Something was divided by zero. */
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
    double v;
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
        char *end;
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
        if (p->percent)
            right *= v; /* 200 + 10% is 220. */
        v = op == '+' ? v + right : v - right;
    }
    return v;
}

/* Rounded to 12 significant digits, so that 0.1 + 0.2 is 0.3. */
static double evaluate(const char *line, parser_t *p)
{
    *p = (parser_t){.at = line};
    double v = sum(p);
    if (*p->at)
        fail(p, WRONG);
    char text[32];
    snprintf(text, sizeof text, "%.11e", v);
    v = strtod(text, NULL);
    return v == 0 ? 0 : v; /* No minus zero. */
}

/* False when the line is not complete or has no number as its result. */
static bool value(const char *line, double *v)
{
    parser_t p;
    *v = evaluate(line, &p);
    return p.status == COMPLETE && isfinite(*v);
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
static int tape_size(const saved_t *saved, size_t loaded)
{
    if (loaded < offsetof(saved_t, tape) || loaded > sizeof *saved || saved->version != VERSION ||
        !memchr(saved->line, 0, sizeof saved->line))
        return -1;
    int used = (int)(loaded - offsetof(saved_t, tape));
    for (int i = 0; i < used;) {
        const char *line = saved->tape + i, *end = memchr(line, 0, (size_t)(used - i));
        double v;
        if (!end || end == line || end - line > LINE_MAX || !value(line, &v))
            return -1;
        i += (int)(end - line) + 1;
    }
    return used;
}

/* --- Typing --- */

static status_t status(const char *line)
{
    parser_t p;
    evaluate(line, &p);
    return p.status;
}

static void start_from_answer(calc_t *c)
{
    double v;
    const char *last = entry(c, 1);
    if (!last || !value(last, &v))
        return;
    plain(c->saved.line, v, 12);
    if (v < 0) {
        char inner[32];
        memcpy(inner, c->saved.line, sizeof inner);
        snprintf(c->saved.line, sizeof c->saved.line, "(%s)", inner);
    }
}

/* Takes a character only if the line can still become complete. Another operator replaces the
 * last one. */
static bool type(calc_t *c, char ch)
{
    char *line = c->saved.line;
    if (!*line && strchr("+-*/^%", ch))
        start_from_answer(c);
    size_t n = strlen(line);
    if (n >= LINE_MAX)
        return false;
    line[n] = ch;
    line[n + 1] = 0;
    if (status(line) != WRONG)
        return true;
    char replaced = n ? line[n - 1] : 0;
    if (replaced && strchr("+-*/^", replaced) && strchr("+*/^", ch)) {
        line[n - 1] = ch;
        line[n] = 0;
        if (status(line) != WRONG)
            return true;
        line[n - 1] = replaced;
    }
    line[n] = 0;
    return false;
}

static void erase(char *line)
{
    size_t n = strlen(line);
    if (n)
        line[--n] = 0;
    /* What is left of a number like 1.5E-7 has to stay a number. */
    while (n && (line[n - 1] == 'E' || (line[n - 1] == '-' && n > 1 && line[n - 2] == 'E')))
        line[--n] = 0;
}

static void finish(calc_t *c)
{
    parser_t p;
    if (!*c->saved.line)
        return;
    double v = evaluate(c->saved.line, &p);
    if (p.status != COMPLETE)
        c->error = "Missing a number";
    else if (p.zero)
        c->error = "Division by zero";
    else if (isnan(v))
        c->error = "Not a real number";
    else if (!isfinite(v))
        c->error = "Too large";
    else {
        append(c, c->saved.line);
        c->saved.line[0] = 0;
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

static char typed(const os_key_t *key)
{
    switch (key->code) {
    case ',':
        return '.';
    case 'x':
    case 0xD7: /* × */
        return '*';
    case 0xF7: /* ÷ */
        return '/';
    default:
        return key->code < 128 && strchr("0123456789.+-*/^%()", key->code) ? (char)key->code : 0;
    }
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

static bool binary(const char *line, const char *at)
{
    if (*at == '-')
        return at > line && strchr("0123456789.)%", at[-1]);
    return *at && strchr("+*/^", *at);
}

/* The piece of the line that ends at `end`: an operator with its spaces, or what stands between
 * two operators. Returns its length in `out`. */
static size_t piece(const char *line, const char *end, const char **start, char *out)
{
    const char *at = end - 1;
    if (binary(line, at)) {
        *start = at;
        strcpy(out, symbol(*at));
        return strlen(out) - (!*end && out[strlen(out) - 1] == ' '); /* Nothing after the end. */
    }
    while (at > line && !binary(line, at - 1))
        at--;
    *start = at;
    size_t n = 0;
    for (; at < end; at++) {
        memcpy(out + n, *at == '-' ? "−" : at, *at == '-' ? 3 : 1);
        n += *at == '-' ? 3 : 1;
    }
    return n;
}

/* Right-aligned, operators in their own colour. A line that is too long loses its start. Returns
 * where it starts. */
static int expression(gfx_surface_t *s, int y, const char *line, os_font_t font, uint16_t ink,
                      uint16_t op_ink)
{
    gfx_style_t style = {os_font(font), GFX_LEFT, 0, {ink, 255}};
    const char *end = line + strlen(line), *start;
    char text[LINE_MAX * 3 + 1];
    int total = 0, ellipsis = gfx_text_width(style.font, "…", 3, 0);
    for (const char *at = end; at > line; at = start)
        total += gfx_text_width(style.font, text, piece(line, at, &start, text), 0);
    int left = total > RIGHT - LEFT ? LEFT + ellipsis : LEFT, x = RIGHT;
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
        style.ink.value = binary(line, start) ? op_ink : ink;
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

/* As large as it fits: smaller type first, then fewer digits, which can mean E notation. Returns
 * where it starts. */
static int result(gfx_surface_t *s, double v, uint16_t ink)
{
    char text[32], shown[48];
    for (int digits = 12; digits > 0; digits--) {
        plain(text, v, digits);
        pretty(shown, text);
        for (int i = digits < 12 ? 3 : 0; i < 4; i++) {
            gfx_fx_t w = number(NULL, 0, 0, shown, SIZES[i], ink);
            if (w <= GFX_FX(RIGHT + 1 - LEFT)) {
                number(s, GFX_FX(RIGHT + 1) - w, 118, shown, SIZES[i], ink);
                return RIGHT + 1 - (w >> 8);
            }
        }
    }
    return LEFT;
}

/* The value of the longest start of the line that is complete. */
static double last_complete(const calc_t *c)
{
    char line[LINE_MAX + 1];
    double v;
    memcpy(line, c->saved.line, sizeof line);
    for (size_t n = strlen(line); n > 0; line[--n] = 0) {
        if (value(line, &v))
            return v;
    }
    const char *last = entry(c, 1);
    return last && value(last, &v) ? v : 0;
}

static void open(void *app, int64_t now)
{
    calc_t *c = app;
    (void)now;
    size_t size = os_load("tape", &c->saved, sizeof c->saved);
    c->used = tape_size(&c->saved, size);
    if (c->used < 0 || status(c->saved.line) == WRONG) {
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
    os_save("tape", &c->saved, offsetof(saved_t, tape) + (size_t)c->used);
}

static bool key(void *app, const os_key_t *key, int64_t now)
{
    calc_t *c = app;
    (void)now;
    if (key->kind == OS_RELEASE)
        return true;
    char *line = c->saved.line;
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
    default:
        if (!typed(key)) {
            c->error = error;
            return false;
        }
        if (type(c, typed(key)))
            c->back = 0;
        else
            c->error = error;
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
    /* Everything is right-aligned, so only the columns from the leftmost text on can change. */
    gfx_rect(s, c->edge, 0, GFX_W - c->edge, GFX_ROWS, (gfx_ink_t){ground, 255});

    const char *earlier = entry(c, c->back + 1);
    int edge = RIGHT;
    double v;
    if (earlier && value(earlier, &v)) {
        char text[32], shown[48];
        plain(text, v, 12);
        pretty(shown, text);
        edge = expression(s, 20, earlier, OS_FONT_14, dim, op);
        int w = number(NULL, 0, 0, shown, 14, dim) >> 8;
        number(s, GFX_FX(RIGHT - w), 38, shown, 14, dim);
        edge = min(edge, RIGHT - w);
    }
    edge = min(edge, expression(s, 68, c->saved.line, OS_FONT_19_BOLD, ink, op));
    if (c->error) {
        gfx_style_t style = {os_font(OS_FONT_19_BOLD), GFX_RIGHT, 0, {op, 255}};
        edge = min(edge, RIGHT - gfx_text(s, RIGHT, 112, c->error, strlen(c->error), &style));
    } else {
        /* Dim while the line does not end yet. After Enter the last result stays as it was. */
        bool whole = value(c->saved.line, &v), bright = whole || (!c->saved.line[0] && entry(c, 1));
        edge = min(edge, result(s, whole ? v : last_complete(c), bright ? hero : dim));
    }
    c->edge = edge > 4 ? edge - 4 : 0;
    return OS_NEVER;
}

const os_app_t app_calculator = {CARDOS_API, sizeof(calc_t), open, close, key, draw};
