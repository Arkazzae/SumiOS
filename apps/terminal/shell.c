/* A read-only shell for the memory card. The source of a pipeline reads a small piece on each
 * frame. Filters consume one line at a time, so even a long search can be interrupted. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "terminal.h"
#include "text.h"

void term_cancel(terminal_t *t)
{
    if (t->file)
        os_close(t->file);
    if (t->folder)
        os_folder_close(t->folder);
    t->file = NULL;
    t->folder = NULL;
    t->completing = false;
}

static void error(terminal_t *t, const char *what, text_t why)
{
    char message[PATH_SIZE + 64];
    snprintf(message, sizeof message, "%s: %s", what, text_in(os_language(), why));
    term_print(t, ERROR, message);
    t->status = 1;
    t->stop = true;
}

static void io_error(terminal_t *t, const char *path)
{
    os_error_t e = os_error();
    error(t, path,
          e == OS_NOT_FOUND ? TEXT_MISSING
          : e == OS_NO_CARD ? TEXT_NO_CARD
          : e == OS_FULL    ? TEXT_TOO_MANY_FILES
                            : TEXT_IO_ERROR);
}

/* The next letter without its case, for ASCII and Russian, with ё as е. Other bytes stay. */
static unsigned lower(const char **p)
{
    unsigned c = (unsigned char)*(*p)++, next = c ? (unsigned char)**p : 0;
    if ((c == 0xd0 || c == 0xd1) && (next & 0xc0) == 0x80) {
        ++*p;
        c = (c & 31) << 6 | (next & 63);
        return c == 0x401 || c == 0x451 ? 0x435 : c >= 0x410 && c <= 0x42f ? c + 32 : c;
    }
    return c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
}

bool term_contains(const char *text, const char *pattern, bool insensitive)
{
    if (!insensitive)
        return strstr(text, pattern) != NULL;
    for (; *text; text++) {
        const char *a = text, *b = pattern;
        while (*a && *b && lower(&b) == lower(&a))
            if (!*b)
                return true;
    }
    return !*pattern;
}

static void emit(terminal_t *t, colour_t colour, const char *line, bool newline)
{
    /* A line may pass several grep -n stages. Add their numbers in front without copying
     * the body repeatedly or borrowing storage from another call. */
    char *start = t->line + PREFIX;
    if (t->stop)
        return;
    for (int i = 0; i < t->filters; i++) {
        filter_t *f = &t->pipe[i];
        if (f->kind == MATCH) {
            f->seen++;
            if (term_contains(line, f->pattern, f->insensitive) == f->invert)
                return;
            f->selected++;
            newline = true;
            if (f->number) {
                char num[12];
                int n = snprintf(num, sizeof num, "%lu:", (unsigned long)f->seen);
                if (line != start)
                    strcpy(start, line);
                start -= n;
                memcpy(start, num, (size_t)n);
                line = start;
            }
        } else if (f->kind == FIRST) {
            if (++f->seen >= f->limit)
                t->stop = true;
        } else {
            f->seen += newline;
            f->total_bytes += (uint32_t)strlen(line) + newline;
            bool word = false;
            for (const char *p = line; *p; p++) {
                bool blank = *p == ' ' || (*p >= '\t' && *p <= '\r');
                f->total_words += !blank && !word;
                word = !blank;
            }
            return;
        }
    }
    term_print(t, colour, line);
}

static void output(terminal_t *t, const char *s)
{
    emit(t, PLAIN, s, true);
}

static void finish(terminal_t *t)
{
    term_cancel(t);
    if (t->status || !t->filters)
        return;
    filter_t *last = &t->pipe[t->filters - 1];
    if (last->kind == MATCH && !last->selected)
        t->status = 1;
    if (last->kind == COUNT) {
        char result[48] = "";
        if (last->lines)
            snprintf(result, sizeof result, "%lu", (unsigned long)last->seen);
        if (last->words)
            snprintf(result + strlen(result), sizeof result - strlen(result), "%s%lu",
                     *result ? " " : "", (unsigned long)last->total_words);
        if (last->bytes)
            snprintf(result + strlen(result), sizeof result - strlen(result), "%s%lu",
                     *result ? " " : "", (unsigned long)last->total_bytes);
        term_print(t, PLAIN, result);
    }
}

/* Accept -n 5, -n5 and the older -5. */
static bool line_count(const command_t *cmd, int *i, uint32_t *count)
{
    *count = 10;
    if (*i == cmd->count || cmd->args[*i][0] != '-')
        return true;
    const char *n = cmd->args[(*i)++] + 1;
    if (!strcmp(n, "-"))
        return true;
    if (*n == 'n') {
        n++;
        if (!*n && *i < cmd->count)
            n = cmd->args[(*i)++];
    }
    if (!*n || strlen(n) > 9 || n[strspn(n, "0123456789")])
        return false;
    *count = (uint32_t)strtoul(n, NULL, 10);
    return true;
}

/* A filter has one filename at the start of a pipeline, and none further along. */
static bool filter(terminal_t *t, const command_t *cmd, const char **file)
{
    const char *name = cmd->args[0];
    filter_t *f = &t->pipe[t->filters++];
    *f = (filter_t){0};
    int i = 1;
    if (!strcmp(name, "head")) {
        f->kind = FIRST;
        if (!line_count(cmd, &i, &f->limit))
            return false;
        if (!f->limit)
            t->stop = true;
    } else {
        f->kind = !strcmp(name, "grep") ? MATCH : COUNT;
        while (i < cmd->count && cmd->args[i][0] == '-' && cmd->args[i][1]) {
            const char *opts = cmd->args[i++] + 1;
            if (!strcmp(opts, "-"))
                break;
            for (; *opts; opts++) {
                if (f->kind == MATCH) {
                    if (!strchr("Finv", *opts))
                        return false;
                    f->number |= *opts == 'n';
                    f->insensitive |= *opts == 'i';
                    f->invert |= *opts == 'v';
                } else {
                    if (!strchr("lwc", *opts))
                        return false;
                    f->lines |= *opts == 'l';
                    f->words |= *opts == 'w';
                    f->bytes |= *opts == 'c';
                }
            }
        }
        if (f->kind == MATCH) {
            if (i == cmd->count)
                return false;
            f->pattern = cmd->args[i++];
        } else if (!f->lines && !f->words && !f->bytes) {
            f->lines = f->words = f->bytes = true;
        }
    }
    if (file && i < cmd->count)
        *file = cmd->args[i++];
    return i == cmd->count && (!file || *file);
}

static void start_file(terminal_t *t, const char *file)
{
    char path[PATH_SIZE];
    os_entry_t e;
    if (!term_path(t, file, path))
        error(t, text_in(os_language(), TEXT_FILE), TEXT_INVALID_PATH);
    else if (!strcmp(path, "/"))
        error(t, file, TEXT_DIRECTORY);
    else if (!os_look(path, &e))
        io_error(t, file);
    else if (e.folder)
        error(t, file, TEXT_DIRECTORY);
    else if (!(t->file = os_open(path, OS_READ)))
        io_error(t, file);
    else if (t->lines_left) {
        t->back = e.size;
        t->last_byte = true;
    }
}

/* Find the start of the last N lines from the end. A final newline ends the last line,
 * so only a newline before it counts as a boundary. */
static void backwards(terminal_t *t)
{
    uint8_t bytes[1024];
    uint32_t n = t->back < sizeof bytes ? t->back : sizeof bytes;
    t->back -= n;
    if (!os_seek(t->file, t->back) || os_read(t->file, bytes, n) != n) {
        io_error(t, "tail");
        return;
    }
    while (n) {
        n--;
        if (!t->last_byte && bytes[n] == '\n' && !--t->lines_left) {
            if (!os_seek(t->file, t->back + n + 1))
                io_error(t, "tail");
            t->back = 0;
            return;
        }
        t->last_byte = false;
    }
    if (!t->back && !os_seek(t->file, 0))
        io_error(t, "tail");
}

static void read_some(terminal_t *t)
{
    uint8_t bytes[1024];
    char *line = t->line + PREFIX;
    size_t n = os_read(t->file, bytes, sizeof bytes);
    if (os_error() != OS_OK) {
        io_error(t, text_in(os_language(), TEXT_READ));
        return;
    }
    for (size_t i = 0; i < n && !t->stop; i++) {
        if (!bytes[i]) {
            error(t, text_in(os_language(), TEXT_READ), TEXT_BINARY);
        } else if (bytes[i] == '\n') {
            line[t->length] = 0;
            emit(t, PLAIN, line, true);
            t->length = 0;
        } else if (t->length == LINE) {
            error(t, text_in(os_language(), TEXT_READ), TEXT_LONG_LINE);
        } else {
            line[t->length++] = (char)bytes[i];
        }
    }
    if (n < sizeof bytes) {
        if (t->length && !t->stop) {
            line[t->length] = 0;
            emit(t, PLAIN, line, false);
        }
        t->stop = true;
    }
}

static void change_folder(terminal_t *t, const command_t *cmd)
{
    char path[PATH_SIZE];
    const char *arg = cmd->count == 1 ? "/" : cmd->args[1];
    bool back = !strcmp(arg, "-");
    if (cmd->count > 2 || t->stages > 1)
        error(t, text_in(os_language(), TEXT_USAGE), TEXT_CD);
    else if (back && !t->previous[0])
        error(t, "cd", TEXT_PREVIOUS);
    else if (!term_path(t, back ? t->previous : arg, path))
        error(t, "cd", TEXT_INVALID_PATH);
    else {
        os_folder_t *folder = os_folder_open(path);
        if (!folder) {
            os_entry_t e;
            if (os_look(path, &e) && !e.folder)
                error(t, arg, TEXT_NOT_DIRECTORY);
            else
                io_error(t, arg);
            return;
        }
        os_folder_close(folder);
        strcpy(t->previous, t->cwd);
        strcpy(t->cwd, path);
        if (back)
            output(t, path);
    }
}

static void entry(terminal_t *t, const os_entry_t *e)
{
    char line[OS_NAME_MAX + 32], size[16] = "-";
    const char *suffix = e->folder && !t->filters ? "/" : "";
    if (t->details) {
        if (!e->folder)
            snprintf(size, sizeof size, "%lu", (unsigned long)e->size);
        snprintf(line, sizeof line, "%c %10s %s%s", e->folder ? 'd' : '-', size, e->name, suffix);
    } else {
        snprintf(line, sizeof line, "%s%s", e->name, suffix);
    }
    emit(t, e->folder ? DIRECTORY : PLAIN, line, true);
}

static void list(terminal_t *t, const command_t *cmd)
{
    int i = 1;
    bool dots = false;
    while (i < cmd->count && cmd->args[i][0] == '-' && cmd->args[i][1]) {
        const char *p = cmd->args[i++] + 1;
        if (!strcmp(p, "-"))
            break;
        for (; *p; p++) {
            if (!strchr("aAl1", *p)) {
                error(t, text_in(os_language(), TEXT_USAGE), TEXT_LS);
                return;
            }
            dots |= *p == 'a';
            t->all |= *p == 'a' || *p == 'A';
            t->details |= *p == 'l';
        }
    }
    char path[PATH_SIZE];
    os_entry_t e;
    if (cmd->count - i > 1 || !term_path(t, i < cmd->count ? cmd->args[i] : ".", path))
        error(t, text_in(os_language(), TEXT_USAGE), TEXT_LS);
    else if (strcmp(path, "/") && os_look(path, &e) && !e.folder)
        entry(t, &e);
    else if (!(t->folder = os_folder_open(path)))
        io_error(t, path);
    else if (dots) {
        e.folder = true;
        strcpy(e.name, ".");
        entry(t, &e);
        strcpy(e.name, "..");
        entry(t, &e);
    }
}

void term_step(terminal_t *t)
{
    if (t->completing) {
        term_completion_step(t);
        return;
    }
    if (t->back)
        backwards(t);
    else if (t->file)
        read_some(t);
    else {
        os_entry_t e;
        for (int i = 0; i < 12 && !t->stop; i++) {
            if (!os_folder_next(t->folder, &e)) {
                if (os_error() != OS_OK)
                    io_error(t, "ls");
                t->stop = true;
            } else if (t->all || e.name[0] != '.') {
                entry(t, &e);
            }
        }
    }
    if (t->stop)
        finish(t);
}

/* Keep the output of help and df stable for filters such as grep. */
static const char *output_language(const terminal_t *t)
{
    return t->filters ? "en" : os_language();
}

static void help(terminal_t *t, const command_t *cmd)
{
    static const text_t overview[ROWS - 1] = {
        TEXT_OVERVIEW_FILES,   TEXT_OVERVIEW_FILTERS, TEXT_OVERVIEW_PATHS,  TEXT_OVERVIEW_COMMANDS,
        TEXT_OVERVIEW_EXAMPLE, TEXT_OVERVIEW_TAB,     TEXT_OVERVIEW_SCROLL, TEXT_OVERVIEW_EXIT,
    };
    static const text_t keys[ROWS - 1] = {
        TEXT_KEYS_HISTORY, TEXT_KEYS_MOVE, TEXT_KEYS_SCROLL, TEXT_KEYS_ENDS,
        TEXT_KEYS_CUT,     TEXT_KEYS_WORD, TEXT_KEYS_CLEAR,  TEXT_KEYS_CANCEL,
    };
    static const text_t syntax[ROWS - 1] = {
        TEXT_SYNTAX_LIST,    TEXT_SYNTAX_READ, TEXT_SYNTAX_GREP,  TEXT_SYNTAX_WC,
        TEXT_SYNTAX_LITERAL, TEXT_SYNTAX_PIPE, TEXT_SYNTAX_PATHS, TEXT_SYNTAX_REDIRECT,
    };
    const text_t *lines = cmd->count == 1                 ? overview
                          : !strcmp(cmd->args[1], "keys") ? keys
                                                          : syntax;
    for (int i = 0; i < ROWS - 1; i++)
        output(t, text_in(output_language(t), lines[i]));
}

static void simple(terminal_t *t, const command_t *cmd)
{
    const char *name = cmd->args[0], *arg = cmd->count > 1 ? cmd->args[1] : "";
    char line[sizeof t->words + 16];
    if (!strcmp(name, "help")) {
        help(t, cmd);
    } else if (!strcmp(name, "pwd")) {
        output(t, t->cwd);
    } else if (!strcmp(name, "cd")) {
        change_folder(t, cmd);
    } else if (!strcmp(name, "ls")) {
        list(t, cmd);
    } else if (!strcmp(name, "cat")) {
        if (cmd->count != 2)
            error(t, text_in(os_language(), TEXT_USAGE), TEXT_CAT);
        else
            start_file(t, arg);
    } else if (!strcmp(name, "tail")) {
        int i = 1;
        if (!line_count(cmd, &i, &t->lines_left) || i + 1 != cmd->count) {
            error(t, text_in(os_language(), TEXT_USAGE), TEXT_TAIL);
            return;
        }
        start_file(t, cmd->args[i]);
        if (!t->lines_left)
            t->stop = true;
    } else if (!strcmp(name, "echo")) {
        bool newline = strcmp(arg, "-n") != 0;
        int pos = 0, first = newline ? 1 : 2;
        for (int i = first; i < cmd->count; i++) {
            if (i != first)
                line[pos++] = ' ';
            size_t n = strlen(cmd->args[i]);
            memcpy(line + pos, cmd->args[i], n);
            pos += (int)n;
        }
        line[pos] = 0;
        if (pos || newline)
            emit(t, PLAIN, line, newline);
    } else if (!strcmp(name, "uname")) {
        if (cmd->count == 1 || !strcmp(arg, "-s"))
            output(t, "SumiOS");
        else if (!strcmp(arg, "-m"))
            output(t, "xtensa");
        else if (!strcmp(arg, "-a"))
            output(t, "SumiOS cardputer-adv xtensa");
        else
            error(t, text_in(os_language(), TEXT_USAGE), TEXT_UNAME);
    } else if (!strcmp(name, "date")) {
        os_time_t tm;
        if (!os_time(&tm)) {
            error(t, "date", TEXT_CLOCK);
            return;
        }
        snprintf(line, sizeof line, "%04d-%02d-%02d %02d:%02d:%02d", tm.year, tm.month, tm.day,
                 tm.hour, tm.minute, tm.second);
        output(t, line);
    } else if (!strcmp(name, "df")) {
        uint32_t free_kb, total;
        if (!os_space(&free_kb, &total)) {
            io_error(t, "df");
            return;
        }
        const char *language = output_language(t);
        bool human = !strcmp(arg, "-h");
        output(t, text_mount(language, line, sizeof line, human ? "MiB" : "KiB"));
        char available[11], capacity[11];
        snprintf(available, sizeof available, "%lu", (unsigned long)(free_kb >> (human ? 10 : 0)));
        snprintf(capacity, sizeof capacity, "%lu", (unsigned long)(total >> (human ? 10 : 0)));
        text_space(language, line, sizeof line, available, capacity);
        if (!t->filters &&
            gfx_text_width(os_font(OS_FONT_MONO_13), line, strlen(line), 0) > COLS * 8)
            text_space_compact(language, line, sizeof line, available, capacity);
        output(t, line);
    } else if (!strcmp(name, "basename") || !strcmp(name, "dirname")) {
        if (cmd->count != 2 || !*arg) {
            error(t, name, TEXT_EXPECTED_PATH);
            return;
        }
        strcpy(line, arg);
        size_t n = strlen(line);
        while (n > 1 && line[n - 1] == '/')
            line[--n] = 0;
        char *slash = strrchr(line, '/');
        if (name[0] == 'b')
            output(t, slash && slash[1] ? slash + 1 : line);
        else if (!slash)
            output(t, ".");
        else {
            while (slash > line && slash[-1] == '/')
                slash--;
            slash[slash == line] = 0;
            output(t, line);
        }
    } else if (!strcmp(name, "clear")) {
        t->used = 0;
    } else if (!strcmp(name, "history")) {
        for (int i = 0; i < t->saved; i++) {
            snprintf(line, sizeof line, "%2d  %s", i + 1, t->history[i]);
            output(t, line);
        }
    } else if (!strcmp(name, "true") || !strcmp(name, "false")) {
        t->status = name[0] == 'f';
    } else {
        error(t, name, TEXT_UNKNOWN);
        t->status = 127;
    }
}

void term_run(terminal_t *t)
{
    t->all = t->details = t->stop = false;
    t->length = t->filters = 0;
    t->back = t->lines_left = 0;
    if (!term_parse(t)) {
        error(t, "sh", TEXT_SYNTAX_ERROR);
        t->status = 2;
        return;
    }
    if (!t->commands[0].count)
        return;
    t->status = 0;
    const char *file = NULL;
    for (int i = 0; i < t->stages; i++) {
        const command_t *cmd = &t->commands[i];
        const char *name = cmd->args[0];
        if (!strcmp(name, "grep") || !strcmp(name, "wc") || !strcmp(name, "head")) {
            if ((!strcmp(name, "wc") && i + 1 != t->stages) || !filter(t, cmd, i ? NULL : &file)) {
                error(t, name, TEXT_SEE_SYNTAX);
                return;
            }
        } else if (i) {
            error(t, name, TEXT_PIPE);
            return;
        }
    }
    if (file)
        start_file(t, file);
    else
        simple(t, t->commands);
    if (t->stop || (!t->file && !t->folder))
        finish(t);
}
