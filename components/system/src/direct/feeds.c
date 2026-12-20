#include "direct.h"
#include <ctype.h>

/* Text only. No links, scripts, external entities or remote images are opened. */
void plain_text(char *s)
{
    char *to = s;
    bool tag = false, space = false;
    for (char *p = s; *p; p++) {
        char c = *p;
        if (c == '<')
            tag = true;
        if (tag) {
            if (c == '>') {
                tag = false;
                space = to != s;
            }
            continue;
        }
        if (c == '&') {
            static const struct {
                const char *name;
                char value;
            } entities[] = {{"&amp;", '&'},   {"&lt;", '<'},   {"&gt;", '>'},  {"&quot;", '"'},
                            {"&apos;", '\''}, {"&#39;", '\''}, {"&nbsp;", ' '}};
            for (size_t i = 0; i < sizeof entities / sizeof *entities; i++) {
                size_t len = strlen(entities[i].name);
                if (!strncmp(p, entities[i].name, len)) {
                    c = entities[i].value;
                    p += len - 1;
                    break;
                }
            }
        }
        if (isspace((unsigned char)c)) {
            space = to != s;
            continue;
        }
        if (space)
            *to++ = ' ';
        space = false;
        *to++ = c;
    }
    *to = 0;
}

typedef struct {
    direct_t *d;
    char tag[100], title[150], date[64], text[1060];
    char *field;
    size_t cap, n, len;
    int count, left;
    bool in_tag, in_item, cd, seen;
    unsigned brackets;
} feed_t;
static void element(feed_t *f)
{
    char *s = f->tag;
    bool end = *s == '/';
    if (end)
        s++;
    s[strcspn(s, " \t\r\n/")] = 0;
    char *part = strrchr(s, ':');
    if (part)
        s = part + 1;
    if (eq(s, "rss") || eq(s, "feed") || eq(s, "RDF"))
        f->seen = true;
    if (eq(s, "entry") || eq(s, "item")) {
        f->field = NULL;
        f->seen = true;
        if (end && f->in_item && f->left > 0) {
            plain_text(f->title);
            plain_text(f->text);
            clip(f->title, sizeof f->title, f->title, false);
            clip(f->text, sizeof f->text, f->text, false);
            char time[6] = "";
            for (char *p = f->date; *p; p++) {
                if (*p == ':' && p - f->date >= 2 && strlen(p) >= 3) {
                    memcpy(time, p - 2, 5);
                    clip(time, sizeof time, time, false);
                    break;
                }
            }
            if (f->title[0] && put(f->d, "%s\t%s\t%s\t%s\n", field(f->d, "name"), f->title, time,
                                   *f->text ? f->text : f->title))
                f->left--;
        }
        f->in_item = !end;
        f->title[0] = f->text[0] = f->date[0] = 0;
        return;
    }
    if (!f->in_item)
        return;
    char *dst = NULL;
    size_t cap = 0;
    if (eq(s, "title")) {
        dst = f->title;
        cap = sizeof f->title;
    } else if (eq(s, "pubDate") || eq(s, "published") || eq(s, "updated")) {
        dst = f->date;
        cap = sizeof f->date;
    } else if (eq(s, "description") || eq(s, "summary") || eq(s, "encoded") || eq(s, "content")) {
        if (!end && f->text[0] && (eq(s, "summary") || eq(s, "description")))
            return;
        dst = f->text;
        cap = sizeof f->text;
    }
    if (!dst)
        return;
    f->field = end ? NULL : dst;
    f->cap = cap;
    f->n = 0;
    if (!end)
        *dst = 0;
}
static void add_char(feed_t *f, char c)
{
    if (f->field && f->n + 1 < f->cap && c) {
        f->field[f->n++] = c;
        f->field[f->n] = 0;
    }
}
static bool feed_piece(void *arg, const uint8_t *bytes, size_t n)
{
    feed_t *f = arg;
    for (size_t i = 0; i < n; i++) {
        char c = (char)bytes[i];
        if (f->cd) {
            if (c == ']' && f->brackets < 2) {
                f->brackets++;
                continue;
            }
            if (c == '>' && f->brackets == 2) {
                f->brackets = 0;
                f->cd = false;
                continue;
            }
            while (f->brackets) {
                add_char(f, ']');
                f->brackets--;
            }
            add_char(f, c);
        } else if (f->in_tag) {
            if (c == '>') {
                f->tag[f->len] = 0;
                f->in_tag = false;
                element(f);
            } else if (f->len + 1 < sizeof f->tag) {
                f->tag[f->len++] = c;
                if (f->len == 8 && !memcmp(f->tag, "![CDATA[", 8)) {
                    f->cd = true;
                    f->in_tag = false;
                }
            }
        } else if (c == '<') {
            f->len = 0;
            f->in_tag = true;
        } else
            add_char(f, c);
    }
    return true;
}
int feed_request(direct_t *d, int max_items)
{
    feed_t f = {.d = d, .left = max_items};
    int r = fetch_url(d, field(d, "url"), false, feed_piece, &f);
    return !r && (!f.seen || f.in_item || f.cd) ? OS_FAILED_REQUEST : r;
}
