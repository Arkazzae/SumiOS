/* Parsing keeps the command intact for history. A completion accepts an unfinished quoted word
 * and replaces only that word, escaping any spaces and shell characters in the completed name. */
#include <stdio.h>
#include <string.h>

#include "terminal.h"

static const char *const names[] = {
    "basename", "cat",  "cd",      "clear", "date", "df",   "dirname", "echo",  "false", "grep",
    "head",     "help", "history", "ls",    "pwd",  "tail", "true",    "uname", "wc",
};

static bool parse(terminal_t *t, bool partial)
{
    char *out = t->words, *limit = out + sizeof t->words;
    const char *s = t->input;
    t->stages = 1;
    command_t *cmd = t->commands;
    cmd->count = 0;
    bool new_word = true;
    while (*s) {
        if (*s == ' ' || *s == '\t') {
            s++;
            new_word = true;
            continue;
        }
        if (*s == '|') {
            if (!cmd->count || t->stages == STAGES)
                return false;
            cmd = &t->commands[t->stages++];
            cmd->count = 0;
            s++;
            continue;
        }
        if (cmd->count == WORDS)
            return false;
        new_word = false;
        t->token_at = (int)(s - t->input);
        cmd->args[cmd->count++] = out;
        char quote = 0;
        while (*s && (quote || !strchr(" \t|", *s))) {
            char c = *s++;
            if (!quote && strchr(";&<>", c))
                return false;
            if ((c == '\'' || c == '"') && (!quote || quote == c)) {
                quote = quote ? 0 : c;
                continue;
            }
            if (c == '$' && quote != '\'') {
                const char *value = NULL;
                char code[12];
                if (*s == '?') {
                    snprintf(code, sizeof code, "%d", t->status);
                    value = code;
                    s++;
                } else {
                    size_t n = strspn(
                        s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
                    if (n == 3 && !strncmp(s, "PWD", n))
                        value = t->cwd;
                    else if (n == 4 && !strncmp(s, "HOME", n))
                        value = "/";
                    if (value)
                        s += n;
                }
                if (value) {
                    size_t n = strlen(value);
                    if (n >= (size_t)(limit - out))
                        return false;
                    memcpy(out, value, n);
                    out += n;
                    continue;
                }
            }
            if (c == '\\' && quote != '\'') {
                if (!*s)
                    return false;
                c = *s++;
            }
            if (limit - out < 2)
                return false;
            *out++ = c;
        }
        if ((quote && !partial) || out == limit)
            return false;
        *out++ = 0;
    }
    if (partial && (!cmd->count || new_word)) {
        if (cmd->count == WORDS)
            return false;
        cmd->args[cmd->count++] = "";
        t->token_at = (int)(s - t->input);
    }
    return cmd->count || t->stages == 1;
}

bool term_parse(terminal_t *t)
{
    return parse(t, false);
}

/* Resolve a logical working directory. Repeated slashes are harmless and /.. stays at /. */
bool term_path(const terminal_t *t, const char *s, char out[PATH_SIZE])
{
    if (!*s)
        return false;
    if (*s == '~' && (!s[1] || s[1] == '/')) {
        strcpy(out, "/");
        s++;
    } else {
        strcpy(out, *s == '/' ? "/" : t->cwd);
    }
    size_t n = strlen(out);
    while (*s) {
        if (*s == '/') {
            s++;
            continue;
        }
        size_t len = strcspn(s, "/");
        if (len == 2 && !strncmp(s, "..", 2)) {
            if (n > 1) {
                while (n > 1 && out[n - 1] != '/')
                    n--;
                if (n > 1)
                    n--;
                out[n] = 0;
            }
        } else if (len != 1 || *s != '.') {
            if (len > OS_NAME_MAX || n + (n > 1) + len >= PATH_SIZE || memchr(s, ':', len) ||
                memchr(s, '\\', len))
                return false;
            if (n > 1)
                out[n++] = '/';
            memcpy(out + n, s, len);
            n += len;
            out[n] = 0;
        }
        s += len;
    }
    return true;
}

static void candidate(terminal_t *t, const char *name, bool directory)
{
    if (t->directories && !directory)
        return;
    const char *slash = strrchr(t->token, '/');
    const char *prefix = slash ? slash + 1 : t->token;
    if ((*name == '.' && *prefix != '.') || strncmp(name, prefix, strlen(prefix)))
        return;
    if (!t->matches) {
        strcpy(t->common, name);
        t->directory = directory;
    } else {
        if (t->matches == 1)
            term_print(t, HINT, t->common);
        if (t->matches < ROWS - 1)
            term_print(t, HINT, name);
        else if (t->matches == ROWS - 1)
            term_print(t, HINT, "...");
        size_t n = 0;
        while (t->common[n] && t->common[n] == name[n])
            n++;
        while (n && ((unsigned char)name[n] & 0xc0) == 0x80)
            n--;
        t->common[n] = 0;
    }
    t->matches++;
}

static void complete_word(terminal_t *t)
{
    if (!t->matches)
        return;
    char replacement[INPUT];
    const char *slash = strrchr(t->token, '/');
    size_t head = slash ? (size_t)(slash + 1 - t->token) : 0;
    if (head + strlen(t->common) + 2 > INPUT)
        return;
    strcpy(t->token + head, t->common);
    size_t n = 0;
    for (const char *s = t->token; *s; s++) {
        if (n + 4 > sizeof replacement)
            return;
        if (strchr(" \\'\"&|$<>;", *s))
            replacement[n++] = '\\';
        replacement[n++] = *s;
    }
    if (t->matches == 1)
        replacement[n++] = t->directory ? '/' : ' ';
    if (t->token_at + n >= INPUT)
        return;
    replacement[n] = 0;
    strcpy(t->input + t->token_at, replacement);
    t->cursor = t->token_at + (int)n;
}

void term_complete(terminal_t *t)
{
    if (!parse(t, true))
        return;
    command_t *cmd = &t->commands[t->stages - 1];
    const char *word = cmd->args[cmd->count - 1];
    if (strlen(word) >= INPUT)
        return;
    strcpy(t->token, word);
    t->matches = 0;
    t->directories = false;
    if (cmd->count == 1) {
        for (size_t i = 0; i < sizeof names / sizeof *names; i++)
            candidate(t, names[i], false);
        complete_word(t);
        return;
    }
    t->directories = !strcmp(cmd->args[0], "cd");
    const char *slash = strrchr(word, '/');
    char parent[INPUT] = ".", path[PATH_SIZE];
    if (slash) {
        size_t n = (size_t)(slash + 1 - word);
        memcpy(parent, word, n);
        parent[n] = 0;
    }
    if (!term_path(t, parent, path))
        return;
    t->folder = os_folder_open(path);
    if (t->folder)
        t->completing = true;
}

void term_completion_step(terminal_t *t)
{
    os_entry_t e;
    for (int i = 0; i < 12; i++) {
        if (!os_folder_next(t->folder, &e)) {
            if (os_error() == OS_OK)
                complete_word(t);
            term_cancel(t);
            return;
        }
        candidate(t, e.name, e.folder);
    }
}
