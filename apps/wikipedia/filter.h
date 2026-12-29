/* The text of an article as Wikipedia sends it, made plain while it goes by: only characters that
 * the fonts have, no empty lines, and no headings without text. What comes out goes to emit(). */
#pragma once
#include "wiki.h"

static void emit(wiki_t *a, const char *s, size_t n);

/* "== Name ==" gives 2 and the name, a line that is no heading 0. */
static int heading(const char *s, size_t n, const char **name, size_t *size)
{
    size_t level = 0, end = n;
    while (level < n && s[level] == '=')
        level++;
    while (end > level && s[end - 1] == '=')
        end--;
    if (level < 2 || level > 6 || n - end != level)
        return 0;
    while (level < end && s[level] == ' ')
        s++, end--, n--;
    while (end > level && s[end - 1] == ' ')
        end--;
    *name = s + level;
    *size = end - level;
    return *size ? (int)level : 0;
}
static size_t cut_at(const char *s, size_t n, size_t most)
{
    if (n <= most)
        return n;
    while (most && ((unsigned char)s[most] & 0xc0) == 0x80)
        most--;
    return most;
}

/* ---- The line ---- */

static void release(wiki_t *a)
{
    static const char marks[] = "======";
    for (int i = 0; i < 5; i++) {
        char *name = a->filter.held[i];
        if (!*name)
            continue;
        emit(a, marks, (size_t)i + 2);
        emit(a, " ", 1);
        emit(a, name, strlen(name));
        emit(a, " ", 1);
        emit(a, marks, (size_t)i + 2);
        emit(a, "\n", 1);
        *name = 0;
    }
}
static void hold(wiki_t *a, int level, const char *name, size_t n)
{
    for (int i = level - 2; i < 5; i++)
        a->filter.held[i][0] = 0;
    char *to = a->filter.held[level - 2];
    n = cut_at(name, n, sizeof a->filter.held[0] - 1);
    memcpy(to, name, n);
    to[n] = 0;
}
static void as_text(wiki_t *a)
{
    filter_t *f = &a->filter;
    release(a);
    emit(a, f->line, f->line_size);
    f->maybe = false;
    f->text = true;
}
static void say(wiki_t *a, const char *s, size_t n)
{
    filter_t *f = &a->filter;
    if (!n)
        return;
    if (!f->text && !f->maybe) {
        f->line_size = 0;
        f->maybe = *s == '=';
        f->space = false;
        if (!f->maybe)
            as_text(a);
    }
    if (f->maybe && f->line_size + n + 1 > sizeof f->line)
        as_text(a);
    if (f->maybe) {
        if (f->space)
            f->line[f->line_size++] = ' ';
        memcpy(f->line + f->line_size, s, n);
        f->line_size += (uint8_t)n;
    } else {
        if (f->space)
            emit(a, " ", 1);
        emit(a, s, n);
    }
    f->space = f->gap = false;
    f->last = s[n - 1];
}
static void left_out(wiki_t *a)
{
    if (!a->filter.gap)
        say(a, "\u2026", 3);
    a->filter.gap = true;
}
static void end_line(wiki_t *a)
{
    filter_t *f = &a->filter;
    if (f->maybe) {
        const char *name;
        size_t size;
        int level = heading(f->line, f->line_size, &name, &size);
        if (level)
            hold(a, level, name, size);
        else
            as_text(a);
    }
    if (f->text)
        emit(a, "\n", 1);
    f->text = f->maybe = f->space = f->gap = false;
    f->last = 0;
}

/* ---- The word ---- */

static void end_word(wiki_t *a)
{
    filter_t *f = &a->filter;
    if (f->phonetic)
        left_out(a);
    else if (f->word_size) {
        /* Names of Greek letters stand in it with spaces around them. */
        const char *p = f->word, *end = p + f->word_size;
        while (p < end) {
            size_t n = 0;
            while (p + n < end && p[n] != ' ')
                n++;
            say(a, p, n);
            p += n;
            if (p < end) {
                f->space = f->text || f->maybe;
                p++;
            }
        }
    }
    f->word_size = 0;
    f->phonetic = f->after_name = false;
}
static void in_word(wiki_t *a, const char *s, size_t n)
{
    filter_t *f = &a->filter;
    if (f->phonetic)
        return;
    if (f->word_size + n > sizeof f->word)
        end_word(a);
    memcpy(f->word + f->word_size, s, n);
    f->word_size += (uint8_t)n;
}
static bool after_letter(const filter_t *f)
{
    char c = f->word_size ? f->word[f->word_size - 1] : f->space ? 0 : f->last;
    return (c >= '0' && c <= '9') || (lower(c) >= 'a' && lower(c) <= 'z');
}

/* A Greek letter alone is a sign, so it gets its name. Several are a word of that language. */
static void end_greek(wiki_t *a)
{
    filter_t *f = &a->filter;
    char name[10];
    const char *s = f->greek && !f->greek_word ? greek_name(f->greek, name) : NULL;
    if (s && (unsigned char)*s >= 0x80) /* µ belongs to its unit. */
        in_word(a, s, strlen(s));
    else if (s) {
        if (after_letter(f))
            in_word(a, " ", 1);
        in_word(a, s, strlen(s));
        f->after_name = true;
    } else if (f->greek) {
        end_word(a);
        left_out(a);
    }
    f->greek = 0;
    f->greek_word = false;
}

/* Digits above the line, 10 for a minus and 11 for a plus. -1 for all other characters. */
static int raised(uint32_t c)
{
    return c == 0xb9                                    ? 1
           : c == 0xb2 || c == 0xb3                     ? (int)c - 0xb0
           : c == 0x2070 || (c >= 0x2074 && c < 0x207a) ? (int)c - 0x2070
           : c == 0x207b                                ? 10
           : c == 0x207a                                ? 11
                                                        : -1;
}
/* The fonts have ¹, ² and ³. A power with other digits becomes ^12, as 10 with a plain 12 behind
 * it would be another number. */
static void end_raised(wiki_t *a)
{
    filter_t *f = &a->filter;
    bool all = true;
    for (int i = 0; i < f->raised_size; i++)
        all &= known(f->raised[i]);
    if (!all)
        in_word(a, "^", 1);
    for (int i = 0; i < f->raised_size; i++) {
        char bytes[4];
        int d = raised(f->raised[i]);
        uint32_t c = all ? f->raised[i] : d == 10 ? 0x2212 : d == 11 ? '+' : (uint32_t)d + '0';
        in_word(a, bytes, utf8(bytes, c));
    }
    f->raised_size = 0;
}

static void filter(wiki_t *a, uint32_t c)
{
    filter_t *f = &a->filter;
    if (c != '\n' && c != '\t' && unseen(c))
        return;
    c = upright(c);
    if (raised(c) >= 0) {
        end_greek(a);
        if (f->raised_size == sizeof f->raised / sizeof *f->raised)
            end_raised(a);
        f->raised[f->raised_size++] = c;
        return;
    }
    if (f->raised_size)
        end_raised(a);
    if (greek(c)) {
        f->greek_word = f->greek != 0;
        f->greek = c;
        return;
    }
    if (f->greek)
        end_greek(a);
    if (c >= 0x2080 && c < 0x208a)
        c = c - 0x2080 + '0';

    char bytes[4];
    char l = bare(c);
    const char *sign;
    if (c == '\n') {
        end_word(a);
        end_line(a);
    } else if (blank(c)) {
        end_word(a);
        f->space = f->text || f->maybe;
    } else if (letter_or_digit(c) && (l || known(c))) {
        if (f->after_name && !(c >= '0' && c <= '9'))
            in_word(a, " ", 1);
        f->after_name = false;
        if (known(c))
            in_word(a, bytes, utf8(bytes, c));
        else
            in_word(a, &l, 1);
    } else if (known(c)) {
        if (f->phonetic && c == '.') /* Between syllables. */
            return;
        end_word(a);
        say(a, bytes, utf8(bytes, c));
    } else if ((sign = counterpart(c))) {
        end_word(a);
        if (*sign >= '0' && *sign <= '9' && f->last >= '0' && f->last <= '9')
            f->space = true; /* 2 1/3 */
        size_t n = strcspn(sign, " ");
        say(a, sign, n);
        f->space |= sign[n] == ' ';
    } else if (c >= 0x250 && c < 0x300) {
        /* Phonetic writing. With holes it says nothing, so the whole word goes. A name such as
         * Məmməd stays. */
        if (c == 0x259 && f->word_size && f->word[0] >= 'A' && f->word[0] <= 'Z')
            in_word(a, "a", 1);
        else
            f->phonetic = true;
    } else {
        end_word(a);
        left_out(a);
    }
}
static void filter_end(wiki_t *a)
{
    if (a->filter.raised_size)
        end_raised(a);
    if (a->filter.greek)
        end_greek(a);
    end_word(a);
    end_line(a);
}
