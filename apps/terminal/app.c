/* The Cardputer has room for 28 columns of the 8 px mono font. Only the line being edited
 * scrolls sideways. Once entered, the whole command wraps into the scrollback. */
#include <stdio.h>
#include <string.h>

#include "terminal.h"
#include "text.h"

_Static_assert(sizeof(terminal_t) <= OS_MEMORY_MAX, "session too large");

static bool continuation(char c)
{
    return ((unsigned char)c & 0xc0) == 0x80;
}

static int before(const char *s, int i)
{
    if (i)
        while (--i && continuation(s[i]))
            ;
    return i;
}

static int after(const char *s, int i)
{
    if (s[i])
        while (continuation(s[++i]))
            ;
    return i;
}

static row_t *next_row(terminal_t *t, colour_t colour)
{
    t->last = (t->last + 1) % BACK;
    if (t->used < BACK)
        t->used++;
    row_t *r = &t->output[t->last];
    r->colour = (uint8_t)colour;
    r->text[0] = 0;
    return r;
}

void term_print(terminal_t *t, colour_t colour, const char *text)
{
    row_t *row = next_row(t, colour);
    int column = 0, pos = 0;
    const char *end = text + strlen(text);
    /* A CR in a Windows line ending counts for wc -c, but takes no column here. */
    if (end > text && end[-1] == '\r')
        end--;
    while (text < end) {
        const char *p = text;
        uint32_t c = gfx_utf8(&text, end);
        if (column == COLS) {
            row = next_row(t, colour == PROMPT ? PLAIN : colour);
            column = pos = 0;
        }
        if (c == '\t') {
            do {
                row->text[pos++] = ' ';
                column++;
            } while (column % 4);
        } else {
            if (c < 32 || c == 127 || c == 0xfffd || c > 0xffff)
                row->text[pos++] = '?';
            else {
                memcpy(row->text + pos, p, (size_t)(text - p));
                pos += (int)(text - p);
            }
            column++;
        }
        row->text[pos] = 0;
    }
}

static void prompt(const terminal_t *t, char out[48])
{
    const char *path = t->cwd + 1;
    const char *prefix = "~";
    if (gfx_text_width(os_font(OS_FONT_MONO_13), path, strlen(path), 0) > 10 * 8) {
        path = strrchr(t->cwd, '/') + 1;
        prefix = ".../";
    } else if (*path) {
        path--;
    }
    if (strlen(path) > 35 ||
        gfx_text_width(os_font(OS_FONT_MONO_13), path, strlen(path), 0) > 11 * 8)
        path = "";
    snprintf(out, 48, "%s%.35s $ ", prefix, path);
}

static void record(terminal_t *t)
{
    char start[48], line[INPUT + sizeof start];
    prompt(t, start);
    snprintf(line, sizeof line, "%s%s", start, t->input);
    term_print(t, PROMPT, line);
    if (!t->input[0] || (t->saved && !strcmp(t->input, t->history[t->saved - 1])))
        return;
    if (t->saved == HISTORY) {
        t->saved--;
        memmove(t->history, t->history + 1, t->saved * sizeof t->history[0]);
    }
    strcpy(t->history[t->saved++], t->input);
}

static void recall(terminal_t *t, int by)
{
    int k = t->recalled + by;
    if (k < 0 || k > t->saved)
        return;
    if (!t->recalled)
        strcpy(t->draft, t->input);
    t->recalled = k;
    strcpy(t->input, k ? t->history[t->saved - k] : t->draft);
    t->cursor = (int)strlen(t->input);
}

static void cut(terminal_t *t, int start, int end)
{
    memmove(t->input + start, t->input + end, strlen(t->input + end) + 1);
    t->cursor = start;
}

static void interrupt(terminal_t *t)
{
    if (t->file || t->folder)
        term_cancel(t);
    else if (t->input[0])
        record(t);
    term_print(t, HINT, "^C");
    t->status = 130;
    t->input[0] = 0;
    t->cursor = t->recalled = t->scroll = 0;
}

static void open(void *app, int64_t now)
{
    (void)now;
    terminal_t *t = app;
    strcpy(t->cwd, "/");
    os_typing(true);
    term_print(t, ACCENT, text_in(os_language(), TEXT_TITLE));
    term_print(t, HINT, text_in(os_language(), TEXT_HINT));
}

static void close(void *app)
{
    term_cancel(app);
    os_typing(false);
}

static bool control(terminal_t *t, unsigned c)
{
    char *s = t->input;
    int i = t->cursor;
    switch (c) {
    case 'a':
        t->cursor = 0;
        break;
    case 'e':
        t->cursor = (int)strlen(s);
        break;
    case 'b':
        t->cursor = before(s, i);
        break;
    case 'f':
        t->cursor = after(s, i);
        break;
    case 'p':
        recall(t, 1);
        break;
    case 'n':
        recall(t, -1);
        break;
    case 'l':
        t->used = 0;
        break;
    case 'u':
        cut(t, 0, i);
        break;
    case 'k':
        s[i] = 0;
        break;
    case 'd':
        cut(t, i, after(s, i));
        break;
    case 'w':
        while (i && s[i - 1] == ' ')
            i--;
        while (i && s[i - 1] != ' ')
            i--;
        cut(t, i, t->cursor);
        break;
    default:
        return false;
    }
    return true;
}

static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    terminal_t *t = app;
    if (k->kind == OS_RELEASE)
        return true;
    unsigned c = k->code;
    bool ctrl = k->held & OS_CTRL;
    if (ctrl && (c == 'c' || c == 'C')) {
        if (k->kind == OS_PRESS)
            interrupt(t);
        return true;
    }
    if (t->file || t->folder) {
        if (c == OS_KEY_ESC)
            interrupt(t);
        return true;
    }
    if (c == OS_KEY_ESC)
        return false;
    if ((k->held & OS_SHIFT) && (c == OS_KEY_UP || c == OS_KEY_DOWN)) {
        int start = t->used > ROWS - 1 ? t->used - (ROWS - 1) : 0;
        t->scroll += c == OS_KEY_UP ? ROWS - 2 : 2 - ROWS;
        t->scroll = t->scroll < 0 ? 0 : t->scroll > start ? start : t->scroll;
        return true;
    }
    t->scroll = 0;
    if (ctrl)
        return control(t, c >= 'A' && c <= 'Z' ? c + 32 : c);
    char *s = t->input;
    int i = t->cursor;
    switch (c) {
    case OS_KEY_ENTER:
        if (k->kind == OS_PRESS) {
            record(t);
            term_run(t);
            s[0] = 0;
            t->cursor = t->recalled = 0;
        }
        break;
    case OS_KEY_UP:
        recall(t, 1);
        break;
    case OS_KEY_DOWN:
        recall(t, -1);
        break;
    case OS_KEY_LEFT:
        t->cursor = before(s, i);
        break;
    case OS_KEY_RIGHT:
        t->cursor = after(s, i);
        break;
    case OS_KEY_BACKSPACE:
        cut(t, before(s, i), i);
        break;
    case OS_KEY_DELETE:
        cut(t, i, after(s, i));
        break;
    case OS_KEY_TAB:
        if (k->kind == OS_PRESS && !s[i])
            term_complete(t);
        break;
    default: {
        char bytes[3];
        size_t n = os_key_text(k, bytes);
        if (!n)
            return false;
        if (strlen(s) + n < INPUT) {
            memmove(s + i + n, s + i, strlen(s + i) + 1);
            memcpy(s + i, bytes, n);
            t->cursor += (int)n;
        }
    }
    }
    return true;
}

/* Colours of paths, the prompt and messages on the black screen. */
static gfx_ink_t ink(int colour)
{
    static const uint32_t colours[] = {0xe5e8e9, 0x86b9ed, 0x9bd786, 0xff9187, 0xa2abb9, 0xe7be77};
    uint32_t c = colours[colour];
    return (gfx_ink_t){gfx_rgb(c >> 16, c >> 8, c), 255};
}

static int print(gfx_surface_t *s, int x, int row, int colour, const char *text, size_t n)
{
    gfx_style_t style = {os_font(OS_FONT_MONO_13), GFX_LEFT, 0, ink(colour)};
    return x + gfx_text(s, x, 15 + row * 14, text, n, &style);
}

static void draw_line(gfx_surface_t *s, int row, int colour, const char *line)
{
    const char *dollar = colour == PROMPT ? strstr(line, " $ ") : NULL;
    int x = 8;
    if (dollar) {
        x = print(s, x, row, DIRECTORY, line, (size_t)(dollar - line));
        x = print(s, x, row, PROMPT, dollar, 3);
        line = dollar + 3;
        size_t verb = strcspn(line, " |");
        x = print(s, x, row, PLAIN, line, verb);
        line += verb;
        colour = ACCENT;
    }
    print(s, x, row, colour, line, strlen(line));
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    terminal_t *t = app;
    if (t->file || t->folder)
        term_step(t);
    gfx_clear(s, 0);
    int lines = t->used < ROWS - 1 ? t->used : ROWS - 1;
    for (int i = 0; i < lines; i++) {
        int at = (t->last - t->scroll - lines + 1 + i + BACK) % BACK;
        const row_t *r = &t->output[at];
        draw_line(s, i, r->colour, r->text);
    }
    if (t->file || t->folder) {
        draw_line(s, lines, HINT, text_in(os_language(), TEXT_READING));
        return now;
    }
    if (t->scroll) {
        char scroll[40];
        text_scroll(os_language(), scroll, sizeof scroll, t->scroll);
        draw_line(s, lines, HINT, scroll);
        return OS_NEVER;
    }
    char start[48], line[INPUT + sizeof start];
    prompt(t, start);
    snprintf(line, sizeof line, "%s%s", start, t->input);
    int cursor = (int)strlen(start) + t->cursor;
    const gfx_font_t *font = os_font(OS_FONT_MONO_13);
    int width = gfx_text_width(font, line, (size_t)cursor, 0);
    int left = 0;
    while (width >= COLS * 8) {
        left = after(line, left);
        width -= 8;
    }
    line[left + gfx_text_fit(font, line + left, strlen(line + left), 0, COLS * 8)] = 0;
    draw_line(s, lines, left ? PLAIN : PROMPT, line + left);
    gfx_rect(s, 8 + width, 16 + lines * 14, 7, 2, ink(PROMPT));
    return OS_NEVER;
}

const os_app_t app_terminal = {SUMIOS_API, sizeof(terminal_t), open, close, key, draw};
