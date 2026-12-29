/* Text from the web, made plain while it goes by: no HTML, one space between words, and only
 * characters that the fonts have. */
#pragma once
/* The Wikipedia app has the tables of characters. Not all of it is needed here. */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../wikipedia/plain.h"

typedef struct {
    char *to;
    uint16_t room, size;
    enum { IN_TEXT, AFTER_LESS, IN_TAG, IN_ENTITY } state;
    bool space;             /* One is due before the next character. */
    bool gap;               /* The last character stands for some that cannot be shown. */
    bool shown;             /* There is more than such gaps. */
    bool full;
    uint8_t held_size;
    char held[12]; /* What may be a tag or an entity. */
} cleaner_t;

static void clean_start(cleaner_t *f, char *to, size_t room)
{
    *f = (cleaner_t){.to = to, .room = (uint16_t)room};
    to[0] = 0;
}
static void clean_add(cleaner_t *f, const char *s)
{
    size_t n = strlen(s);
    memcpy(f->to + f->size, s, n + 1);
    f->size += (uint16_t)n;
}
static void clean_put(cleaner_t *f, uint32_t c)
{
    static const char dots[] = "\u2026";
    if (f->full)
        return;
    if (c < 32 || (c >= 0x7f && c <= 0xa0) || c == 0x2028 || c == 0x2029 || blank(c)) {
        f->space = f->size > 0;
        return;
    }
    char one[5], s[12];
    one[utf8(one, c)] = 0;
    tidy(s, sizeof s, one);
    if (!*s)
        return;
    bool gap = !known(c) && !strcmp(s, dots);
    if (gap && f->gap) {
        f->space = false;
        return;
    }
    /* Room for the sign that the text goes on is kept free. */
    if (f->size + f->space + strlen(s) + sizeof dots > f->room) {
        f->full = true;
        if (!f->gap)
            clean_add(f, dots);
        return;
    }
    if (f->space)
        clean_add(f, " ");
    clean_add(f, s);
    f->space = false;
    f->gap = gap;
    f->shown |= !gap;
}

/* 1 for a tag inside a line, 2 for one that parts words, 0 for something else. */
static int tag_kind(const cleaner_t *f)
{
    static const char inside[] = " a abbr b bdi big cite code del em font i img ins kbd mark q s "
                                 "samp small span strike strong sub sup time tt u var wbr ";
    static const char parting[] = " blockquote br center dd div dl dt h1 h2 h3 h4 h5 h6 hr li ol p "
                                  "pre script style table tbody td tfoot th thead tr ul ";
    char name[sizeof f->held + 3] = " ";
    size_t from = f->held_size && f->held[0] == '/', n = 1;
    for (size_t i = from; i < f->held_size; i++)
        name[n++] = (char)lower(f->held[i]);
    if (n == 1)
        return 0;
    name[n++] = ' ';
    name[n] = 0;
    return strstr(inside, name) ? 1 : strstr(parting, name) ? 2 : 0;
}
/* The character of `held`, 0 when it is no entity. */
static uint32_t entity(const cleaner_t *f)
{
    static const struct {
        char name[7];
        uint16_t c;
    } names[] = {
        {"amp", '&'},      {"lt", '<'},        {"gt", '>'},        {"quot", '"'},
        {"apos", '\''},    {"nbsp", ' '},      {"shy", 0xad},      {"ensp", ' '},
        {"emsp", ' '},     {"thinsp", ' '},    {"ndash", 0x2013},  {"mdash", 0x2014},
        {"lsquo", 0x2018}, {"rsquo", 0x2019},  {"sbquo", 0x201a},  {"ldquo", 0x201c},
        {"rdquo", 0x201d}, {"bdquo", 0x201e},  {"laquo", 0xab},    {"raquo", 0xbb},
        {"hellip", 0x2026}, {"bull", 0x2022},  {"middot", 0xb7},   {"copy", 0xa9},
        {"reg", 0xae},     {"trade", 0x2122},  {"deg", 0xb0},      {"times", 0xd7},
        {"euro", 0x20ac},  {"pound", 0xa3},    {"sect", 0xa7},     {"oacute", 0xf3},
        {"Oacute", 0xd3},  {"eacute", 0xe9},   {"rarr", 0x2192},   {"larr", 0x2190},
    };
    const char *p = f->held, *end = p + f->held_size;
    if (p < end && *p == '#') {
        bool hex = ++p < end && lower(*p) == 'x';
        uint32_t c = 0;
        if ((p += hex) == end)
            return 0;
        for (; p < end; p++) {
            int d = lower(*p);
            d = d >= '0' && d <= '9' ? d - '0' : hex && d >= 'a' && d <= 'f' ? d - 'a' + 10 : -1;
            if (d < 0)
                return 0;
            c = c > 0x10ffff ? c : c * (hex ? 16 : 10) + (uint32_t)d;
        }
        return !c || c > 0x10ffff || (c >= 0xd800 && c < 0xe000) ? 0xfffd : c;
    }
    for (size_t i = 0; i < sizeof names / sizeof *names; i++)
        if (strlen(names[i].name) == f->held_size && !memcmp(names[i].name, p, f->held_size))
            return names[i].c;
    return 0;
}
/* It was ordinary text after all. */
static void clean_release(cleaner_t *f)
{
    clean_put(f, f->state == IN_ENTITY ? '&' : '<');
    for (int i = 0; i < f->held_size; i++)
        clean_put(f, (uint8_t)f->held[i]);
    f->state = IN_TEXT;
}
static void clean(cleaner_t *f, uint32_t c)
{
    bool plain = (c >= '0' && c <= '9') || (lower((int)c) >= 'a' && lower((int)c) <= 'z');
    if (f->state == IN_TAG) {
        if (c == '>')
            f->state = IN_TEXT;
        return;
    }
    if (f->state == AFTER_LESS) {
        bool sign = f->held_size ? f->held[0] == '!' && c == '-' : c == '/' || c == '!';
        if ((plain || sign) && f->held_size < sizeof f->held) {
            f->held[f->held_size++] = (char)c;
            if (f->held_size == 3 && !memcmp(f->held, "!--", 3))
                f->state = IN_TAG;
            return;
        }
        int kind = c == '>' || c == '/' || c <= ' ' ? tag_kind(f) : 0;
        if (kind) {
            f->state = c == '>' ? IN_TEXT : IN_TAG;
            f->space |= kind == 2 && f->size;
            return;
        }
        clean_release(f);
    } else if (f->state == IN_ENTITY) {
        if ((plain || (c == '#' && !f->held_size)) && f->held_size < sizeof f->held) {
            f->held[f->held_size++] = (char)c;
            return;
        }
        uint32_t meant = c == ';' ? entity(f) : 0;
        if (meant) {
            f->state = IN_TEXT;
            clean_put(f, meant);
            return;
        }
        clean_release(f);
    }
    if (c == '<' || c == '&') {
        f->state = c == '<' ? AFTER_LESS : IN_ENTITY;
        f->held_size = 0;
    } else
        clean_put(f, c);
}
/* Nothing at all remains of a text that the fonts cannot show. */
static void clean_end(cleaner_t *f)
{
    if (f->state == AFTER_LESS || f->state == IN_ENTITY)
        clean_release(f);
    if (!f->shown)
        f->to[f->size = 0] = 0;
}
