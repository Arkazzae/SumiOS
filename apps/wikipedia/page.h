/* Pages. Each is laid out from its first byte, so a page is a place in the text and nothing more.
 */
#pragma once
#include "article.h"

enum {
    LEFT = 12,
    COLUMN = 216,
    LEADING = 17,
    FIRST_LINE = 20,
    LAST_LINE = 110,
    PARAGRAPH = 4,
    LOOKAHEAD = 1536, /* More than any line, with the start of the next one. */
    TEAR_LAST = 64,   /* The lowest line with room for a torn edge and its words below it. */
};

static size_t title_line(const char *t)
{
    return line_bytes(t, Title, COLUMN);
}
/* The top of the first page: the title, the description and a line. Returns where the line is. */
static int title_rule(const row_t *r)
{
    char title[2 * TITLE_SIZE];
    tidy(title, sizeof title, r->title);
    int y = title[title_line(title)] ? 46 : 24;
    return *r->about ? y + 16 + 7 : y + 9;
}

/* The page at `from`. False when its text is not all there yet, then `p` is of no use. */
static bool lay(wiki_t *a, uint32_t from, page_t *p)
{
    uint32_t at = from;
    int top = from ? FIRST_LINE : title_rule(&a->article) + 18, y = top;
    int kind = TEXT_LINE; /* Of the line above. */
    int chain = -1;       /* Where headings without text below them begin on the page. */
    uint32_t chain_at = from;
    bool begins = true; /* A paragraph, or the rest of one. */
    *p = (page_t){.from = from};
    if (from) {
        const char *t = text_at(a, from - 1, LOOKAHEAD);
        if (!t)
            return false;
        begins = *t == '\n';
    }
    while (p->count < LINES) {
        const char *t = text_at(a, at, LOOKAHEAD);
        if (!t)
            return false;
        while (begins && *t == '\n') {
            t++;
            at++;
        }
        if (!*t) {
            if (!a->done || at < a->total)
                return false;
            chain = -1;
            break;
        }
        if (a->cut && at == a->cut_at) {
            if (p->count && y > TEAR_LAST)
                break;
            y += p->count ? 9 : from ? 12 : -7;
            p->line[p->count++] = (line_t){.at = at, .y = (uint8_t)y, .kind = TEAR};
            at = a->total;
            chain = -1;
            break;
        }
        const char *end = t + strcspn(t, "\n");
        if (!*end && !a->done)
            return false; /* The last word may go on. */
        const char *name = NULL;
        size_t size;
        int level = begins ? heading(t, (size_t)(end - t), &name, &size) : 0;
        if (level) {
            if (chain < 0) {
                chain = p->count;
                chain_at = at;
            }
            bool section = level == 2;
            int count = p->count;
            char part[176];
            size = cut_at(name, size, sizeof part - 1);
            memcpy(part, name, size);
            part[size] = 0;
            const char *rest = part;
            for (bool first = true; *rest && p->count < LINES; first = false) {
                size_t n = line_bytes(rest, section ? Medium : SmallB, COLUMN);
                if (p->count)
                    y += first ? LEADING + (section ? 10 : 5) : section ? 20 : LEADING;
                else
                    y += section;
                p->line[p->count++] = (line_t){.at = at + (uint32_t)(name - t + (rest - part)),
                                               .size = (uint16_t)n,
                                               .y = (uint8_t)(y < 250 ? y : 250),
                                               .kind = section ? SECTION : SUBSECTION};
                rest = line_next(rest, n);
            }
            if (y > LAST_LINE && count) {
                p->count = (uint8_t)count;
                break;
            }
            kind = section ? SECTION : SUBSECTION;
            p->line[p->count - 1].rule = section;
            at += (uint32_t)(end - t) + (*end != 0);
        } else {
            if (p->count)
                y += kind == SECTION      ? LEADING + 6
                     : kind == SUBSECTION ? LEADING + 1
                     : begins             ? LEADING + PARAGRAPH
                                          : LEADING;
            if (y > LAST_LINE)
                break;
            size_t n = line_bytes(t, Small, COLUMN);
            p->line[p->count++] = (line_t){.at = at, .size = (uint16_t)n, .y = (uint8_t)y};
            begins = t[n] == '\n';
            at += (uint32_t)(line_next(t, n) - t);
            chain = -1;
            kind = TEXT_LINE;
        }
        if (level)
            begins = true;
    }
    /* Headings do not stay behind without their text, unless the page has nothing else. */
    if (chain > 0) {
        p->count = (uint8_t)chain;
        at = chain_at;
    }
    p->next = at;
    return true;
}

static void show_page(wiki_t *a, const page_t *p)
{
    a->page = *p;
    a->state = FOUND;
    a->turning = a->stuck = false;
    a->stale = true;
}

/* The page on the screen ends where the text was cut short. */
static bool torn(const wiki_t *a)
{
    return a->page.count && a->page.line[a->page.count - 1].kind == TEAR;
}
static void push(wiki_t *a, uint32_t at)
{
    if (a->back_count == BACK)
        memmove(a->back, a->back + 1, sizeof *a->back * --a->back_count);
    a->back[a->back_count++] = at;
}
static void forward(wiki_t *a, int64_t now)
{
    page_t p;
    if (a->done && a->page.next >= a->total) {
        a->turning = false;
        return;
    }
    if (lay(a, a->page.next, &p)) {
        if (!p.count) {
            a->turning = false;
            return;
        }
        push(a, a->page.from);
        show_page(a, &p);
    } else if (a->done) {
        a->turning = false;
        a->stale = true; /* The footer says what is missing. */
    } else if (!a->turning) {
        a->turning = true; /* As soon as its text is there. */
        a->said = now;
    }
}
static void backward(wiki_t *a)
{
    page_t p;
    uint32_t here = a->page.from, at = 0;
    a->turning = false;
    if (!here)
        return;
    if (a->back_count) {
        at = a->back[a->back_count - 1];
        if (!lay(a, at, &p)) {
            a->stale = true;
            return;
        }
        a->back_count--;
    } else {
        /* From the last heading before, page by page up to here. */
        for (int i = 0; i < a->head_count && a->heads[i].at < here; i++)
            at = a->heads[i].at;
        for (;; at = p.next) {
            if (!lay(a, at, &p)) {
                a->stale = true;
                return;
            }
            if (p.next >= here || p.next <= at)
                break;
        }
    }
    show_page(a, &p);
}
/* A place from the contents. */
static void jump(wiki_t *a, uint32_t at)
{
    page_t p;
    if (!lay(a, at, &p)) {
        a->stale = true;
        return;
    }
    a->back_count = 0;
    show_page(a, &p);
}
