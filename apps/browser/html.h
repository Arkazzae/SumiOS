#pragma once
#include "../search/json.h"
#include "url.h"

/* A page is a temporary file of fixed-width rows followed by the resolved
 * link addresses. Back needs no new request, even on a large page. */
enum { VISIBLE = 6, MAX_ROWS = 8192, LINK_SPACE = 28672, BATCH = 16 };
enum { BODY_TEXT, HEADING_TEXT, ANCHOR_TEXT, IMAGE_TEXT };
typedef struct {
    uint16_t link; /* offset plus one, or 0 */
    uint8_t style;
    char text[93];
} web_row_t;

typedef struct {
    os_file_t *file;
    char url[ADDRESS], title[80];
    int count, top, cursor;
    bool image, clipped, search;
} web_page_t;

typedef struct {
    web_page_t *page;
    char base[ADDRESS], links[LINK_SPACE];
    int saved, pending;
    web_row_t rows[BATCH], line;
    char word[93], tag[1024], entity[18], hidden[12];
    int letters, tag_size, entity_size;
    char quote;
    bool inside, overflow, comment, heading, title, space, error, plain;
    char partial[5];
    int used, need;
    json_t json;
    char found[ADDRESS], label[160];
    bool list, too_long;
} html_t;

static int encode_utf8(char *out, unsigned c)
{
    if (!c || (c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff)
        c = '?';
    if (c < 128) {
        out[0] = (char)c;
        return 1;
    }
    int n = c < 2048 ? 2 : c < 65536 ? 3 : 4;
    for (int i = n - 1; i; i--) {
        out[i] = (char)(128 | (c & 63));
        c >>= 6;
    }
    out[0] = (char)((n == 2 ? 192 : n == 3 ? 224 : 240) | c);
    return n;
}

static unsigned entity(const char *s)
{
    static const struct {
        const char *name;
        unsigned c;
    } names[] = {{"amp", '&'},     {"quot", '"'},   {"lt", '<'},     {"gt", '>'},
                 {"apos", '\''},   {"nbsp", ' '},   {"ndash", 8211}, {"mdash", 8212},
                 {"hellip", 8230}, {"rsquo", '\''}, {"lsquo", '\''}, {"rdquo", '"'},
                 {"ldquo", '"'}};
    if (*s == '#') {
        s++;
        int radix = lower(*s) == 'x' ? 16 : 10;
        if (radix == 16)
            s++;
        char *end;
        unsigned long c = strtoul(s, &end, radix);
        return !*end && c >= 32 && c <= 0x10ffff ? (unsigned)c : 0;
    }
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
        if (!strcmp(names[i].name, s))
            return names[i].c;
    return 0;
}

static void drain(html_t *p)
{
    if (p->pending && !p->error &&
        !os_write(p->page->file, p->rows, p->pending * sizeof(web_row_t)))
        p->error = true;
    p->pending = 0;
}

static void new_line(html_t *p)
{
    if (!p->line.text[0])
        return;
    if (p->page->count == MAX_ROWS)
        p->page->clipped = true;
    else if (!p->error) {
        p->rows[p->pending++] = p->line;
        p->page->count++;
        if (p->pending == BATCH)
            drain(p);
    }
    p->line.text[0] = 0;
}

static void word_end(html_t *p)
{
    if (!p->letters)
        return;
    char *text = p->line.text;
    size_t n = strlen(text);
    os_font_t font = p->line.style == BODY_TEXT ? Caption : CaptionB;
    if (n && (n + 1 + p->letters >= sizeof p->line.text ||
              width(text, font) + width(" ", font) + width(p->word, font) > 208)) {
        new_line(p);
        n = 0;
    }
    if (n)
        text[n++] = ' ';
    if (width(p->word, font) <= 208)
        memcpy(text + n, p->word, p->letters + 1);
    else {
        for (const char *q = p->word; *q;) {
            const char *end = next_char(q);
            size_t k = end - q;
            memcpy(text + n, q, k);
            text[n + k] = 0;
            if (width(text, font) > 208) {
                text[n] = 0;
                new_line(p);
                memcpy(text, q, k);
                text[k] = 0;
                n = 0;
            }
            n += k;
            q = end;
        }
    }
    p->letters = 0;
}

static void end_block(html_t *p)
{
    word_end(p);
    new_line(p);
}

static void character(html_t *p, const char *bytes, int n)
{
    if (p->title) {
        size_t used = strlen(p->page->title);
        if (used + n + 1 < sizeof p->page->title) {
            if ((unsigned char)*bytes <= ' ')
                p->space = used > 0;
            else {
                if (p->space)
                    p->page->title[used++] = ' ';
                p->space = false;
                memcpy(p->page->title + used, bytes, n);
                p->page->title[used + n] = 0;
            }
        }
        return;
    }
    if ((unsigned char)*bytes <= ' ') {
        word_end(p);
        if (*bytes == '\n' && p->plain)
            new_line(p);
        return;
    }
    if (p->letters + n >= (int)sizeof p->word) {
        end_block(p);
    }
    memcpy(p->word + p->letters, bytes, n);
    p->letters += n;
    p->word[p->letters] = 0;
}

static void phrase(html_t *p, const char *s)
{
    while (*s) {
        const char *end = next_char(s);
        if (end - s <= 4 && valid_utf8(s, end - s))
            character(p, s, (int)(end - s));
        s = end;
    }
}

static void set_link(html_t *p, const char *target, int style)
{
    end_block(p);
    p->line.link = 0;
    p->line.style = p->heading ? HEADING_TEXT : BODY_TEXT;
    if (!target)
        return;
    int len = (int)strlen(target) + 1;
    if (p->saved + len <= LINK_SPACE) {
        p->line.link = (uint16_t)(p->saved + 1);
        p->line.style = style;
        memcpy(p->links + p->saved, target, len);
        p->saved += len;
    } else
        p->page->clipped = true;
}

static bool attr(const char *s, const char *name, char *out, size_t cap)
{
    while (*s) {
        s += strspn(s, " \t\r\n/");
        size_t n = strcspn(s, "= \t\r\n/");
        bool match = n == strlen(name) && starts(s, name);
        s += n;
        s += strspn(s, " \t\r\n");
        if (*s != '=')
            continue;
        s++;
        s += strspn(s, " \t\r\n");
        char quote = (*s == '\'' || *s == '"') ? *s++ : 0;
        size_t written = 0;
        while (*s && (quote ? *s != quote : (unsigned char)*s > 32)) {
            if (match) {
                if (written + 1 >= cap)
                    return false;
                if (starts(s, "&amp;")) {
                    out[written++] = '&';
                    s += 5;
                    continue;
                }
                out[written++] = *s;
            }
            s++;
        }
        if (match) {
            out[written] = 0;
            return written && (!quote || *s == quote);
        }
        if (*s)
            s++;
    }
    return false;
}

static void tag_end(html_t *p)
{
    p->tag[p->tag_size] = 0;
    const char *at = p->tag;
    bool close = *at == '/';
    if (close)
        at++;
    size_t n = strcspn(at, " \t\r\n/");
    char tag[12];
    if (!n || n >= sizeof tag)
        return;
    for (size_t i = 0; i < n; i++)
        tag[i] = (char)lower(at[i]);
    tag[n] = 0;
    if (*p->hidden) {
        if (close && !strcmp(tag, p->hidden))
            p->hidden[0] = 0;
        return;
    }
    if (!strcmp(tag, "script") || !strcmp(tag, "style") || !strcmp(tag, "svg") ||
        !strcmp(tag, "template") || !strcmp(tag, "iframe")) {
        if (!close && p->tag[p->tag_size - 1] != '/')
            strcpy(p->hidden, tag);
        return;
    }
    if (!strcmp(tag, "title")) {
        p->title = !close;
        return;
    }
    if (!strcmp(tag, "body"))
        p->title = false;
    bool pic = !strcmp(tag, "img");
    if (!strcmp(tag, "a") || !strcmp(tag, "base") || pic) {
        char value[ADDRESS], url[ADDRESS];
        if (pic && p->line.link) {
            if (attr(at + n, "alt", value, sizeof value))
                phrase(p, value);
            else
                phrase(p, T(PICTURE));
            return;
        }
        if (close) {
            if (!strcmp(tag, "a"))
                set_link(p, NULL, 0);
            return;
        }
        if (p->overflow || !attr(at + n, pic ? "src" : "href", value, sizeof value) ||
            !address(url, p->base, value))
            return;
        if (!strcmp(tag, "base")) {
            strcpy(p->base, url);
            return;
        }
        set_link(p, url, pic ? IMAGE_TEXT : ANCHOR_TEXT);
        if (pic) {
            phrase(p, T(PICTURE));
            if (attr(at + n, "alt", value, sizeof value)) {
                word_end(p);
                phrase(p, value);
            }
            set_link(p, NULL, 0);
        }
        return;
    }
    if (n == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6') {
        end_block(p);
        p->heading = !close;
        if (!p->line.link)
            p->line.style = close ? BODY_TEXT : HEADING_TEXT;
        return;
    }
    static const char *const blocks[] = {"div",  "p",   "br",         "li",      "tr",
                                         "ul",   "ol",  "section",    "article", "hr",
                                         "main", "pre", "blockquote", "header",  "footer"};
    for (unsigned i = 0; i < sizeof blocks / sizeof *blocks; i++)
        if (!strcmp(tag, blocks[i])) {
            end_block(p);
            if (!close && !strcmp(tag, "li"))
                phrase(p, "- ");
            return;
        }
}

static void literal_entity(html_t *p)
{
    p->entity[p->entity_size] = 0;
    phrase(p, p->entity);
    p->entity_size = 0;
}

static void html_feed(html_t *p, const char *data, int count)
{
    for (int i = 0; i < count && !p->error && p->page->count < MAX_ROWS; i++) {
        unsigned char c = (unsigned char)data[i];
        if (p->inside && !p->tag_size && !*p->hidden && c != '/' && c != '!' && c != '?' &&
            !(c >= 'a' && c <= 'z') && !(c >= 'A' && c <= 'Z')) {
            p->inside = false;
            character(p, "<", 1);
        }
        if (p->inside) {
            if (p->comment) {
                if (c == '>' && p->tag[0] == '-' && p->tag[1] == '-')
                    p->comment = p->inside = false;
                p->tag[0] = p->tag[1];
                p->tag[1] = (char)c;
                continue;
            }
            if (p->quote) {
                if (c == p->quote)
                    p->quote = 0;
            } else if (c == '>') {
                tag_end(p);
                p->inside = false;
                continue;
            } else if ((c == '\'' || c == '"') && !*p->hidden)
                p->quote = (char)c;
            else if (c == '<' && *p->hidden) {
                p->tag_size = 0;
                continue;
            }
            if (p->tag_size < (int)sizeof p->tag - 1)
                p->tag[p->tag_size++] = (char)c;
            else
                p->overflow = true;
            if (p->tag_size == 3 && !memcmp(p->tag, "!--", 3) && !*p->hidden)
                p->comment = true;
            continue;
        }
        if (p->used) {
            if ((c & 192) == 128) {
                p->partial[p->used++] = (char)c;
                if (p->used == p->need) {
                    if (valid_utf8(p->partial, p->used))
                        character(p, p->partial, p->used);
                    p->used = 0;
                }
                continue;
            }
            p->used = 0;
        }
        if (p->entity_size) {
            if (c == ';') {
                p->entity[p->entity_size] = 0;
                unsigned v = entity(p->entity + 1);
                if (v) {
                    char encoded[4];
                    character(p, encoded, encode_utf8(encoded, v));
                    p->entity_size = 0;
                    continue;
                }
            } else if (c > 32 && c < 127 && c != '<' && c != '&' &&
                       p->entity_size < (int)sizeof p->entity - 1) {
                p->entity[p->entity_size++] = (char)c;
                continue;
            }
            literal_entity(p);
        }
        if (c == '<' && !p->plain) {
            p->inside = true;
            p->tag_size = 0;
            p->overflow = false;
        } else if (!*p->hidden) {
            if (c == '&' && !p->plain)
                p->entity[p->entity_size++] = '&';
            else if (c < 128)
                character(p, data + i, 1);
            else if (c >= 194 && c <= 244) {
                p->partial[p->used++] = (char)c;
                p->need = c < 224 ? 2 : c < 240 ? 3 : 4;
            }
        }
    }
    if (p->page->count == MAX_ROWS)
        p->page->clipped = true;
}

static void search_event(void *context, const json_t *j, moment_t what, uint32_t c)
{
    html_t *p = context;
    if (what == OPENS && j->depth == 1)
        p->list = json_list(j);
    if (!p->list || j->depth < 2)
        return;
    if (j->depth == 2 && what == OPENS) {
        p->found[0] = p->label[0] = 0;
        p->too_long = false;
    } else if (j->depth == 2 && what == CLOSES && !p->too_long) {
        char url[ADDRESS];
        if (*p->found && address(url, NULL, p->found)) {
            set_link(p, url, ANCHOR_TEXT);
            phrase(p, *p->label ? p->label : url + 8);
            set_link(p, NULL, 0);
        }
    } else if (what == CHARACTER) {
        bool url = j->depth == 2 && j->at[2] == URL;
        if (!url && !(j->depth == 4 && j->at[2] == TITLE && j->at[4] == VALUE))
            return;
        char *s = url ? p->found : p->label;
        size_t n = strlen(s), cap = url ? sizeof p->found : sizeof p->label;
        char bytes[4];
        int k = encode_utf8(bytes, c);
        if (n + k < cap) {
            memcpy(s + n, bytes, k);
            s[n + k] = 0;
        } else if (url)
            p->too_long = true;
    }
}

static bool html_finish(html_t *p)
{
    if (p->page->search && (!p->list || !json_whole(&p->json)))
        return false;
    if (p->entity_size)
        literal_entity(p);
    end_block(p);
    drain(p);
    return !p->error && (!p->saved || os_write(p->page->file, p->links, p->saved));
}
