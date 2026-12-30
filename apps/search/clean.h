/* Text from the web, made plain while it goes by: one space between words, and only characters that
 * the fonts have. Both sources send plain text, so a < is a < and no tag. */
#pragma once
/* The Wikipedia app has the tables of characters. Not all of it is needed here. */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../wikipedia/plain.h"

typedef struct {
    char *to;
    uint16_t room, size;
    bool space; /* One is due before the next character. */
    bool gap;   /* The last character stands for some that cannot be shown. */
    bool shown; /* There is more than such gaps. */
    bool full;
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
static void clean(cleaner_t *f, uint32_t c)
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

/* Nothing at all remains of a text that the fonts cannot show. */
static void clean_end(cleaner_t *f)
{
    if (!f->shown)
        f->to[f->size = 0] = 0;
}
