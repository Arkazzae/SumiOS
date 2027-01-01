#pragma once
#include "json.h"
#include "url.h"

/* A page is a temporary file of fixed-width rows followed by the resolved
 * link addresses. Back needs no new request, even on a large page. */
enum { VISIBLE = 6, MAX_ROWS = 8192, LINK_SPACE = 28672, BATCH = 16, SPANS = 4 };
enum { ROOM = 218, INDENT = 11, IMAGE_INDENT = 18 }; /* Pixels of a line of text. */
enum { BODY_TEXT, NOTE_TEXT, HEADING_TEXT, TITLE_TEXT, IMAGE_TEXT };
typedef struct {
    uint16_t link;    /* offset plus one */
    uint8_t from, to; /* bytes of the text */
} web_span_t;

typedef struct {
    web_span_t span[SPANS];
    uint8_t style, spans;
    bool start, item, bullet; /* start: a block begins, so it gets room above */
    char text[107];
} web_row_t;

typedef struct {
    os_file_t *file;
    char url[ADDRESS], title[80];
    int count, top, body; /* body: where the text starts, after the menus of a site */
    uint16_t link;        /* the selected one, or 0 */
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
    uint8_t style;
    uint16_t link; /* of the words being read, or 0 */
    bool gap, start, item, bullet, closing;
    bool cell, pre; /* cell: a cell without a word so far */
    bool main, found_body;
    int paragraph, heading; /* The row each last started in. */
    bool inside, overflow, comment, title, space, error, plain;
    char partial[5];
    int used, need;
    json_t json;
    char found[ADDRESS], label[160];
    bool list, too_long;
} html_t;

static os_font_t face(int style)
{
    return style == TITLE_TEXT     ? Medium
           : style == HEADING_TEXT ? SmallB
           : style == NOTE_TEXT    ? Caption
                                   : Small;
}

static int inset(int style, bool item)
{
    return style == IMAGE_TEXT ? IMAGE_INDENT : item ? INDENT : 0;
}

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
    if (p->page->count >= MAX_ROWS && !p->closing)
        p->page->clipped = true;
    else if (!p->error) {
        p->rows[p->pending++] = p->line;
        p->page->count++;
        if (p->pending == BATCH)
            drain(p);
    }
    p->line = (web_row_t){0};
}

/* Put bytes at the end of the line and stretch the link they belong to. */
static void place(html_t *p, const char *bytes, int n, bool space)
{
    web_row_t *r = &p->line;
    int at = (int)strlen(r->text);
    p->cell = false;
    if (!at) {
        r->style = p->style;
        r->start = p->start;
        r->item = p->item;
        r->bullet = p->bullet;
        p->start = p->bullet = false;
    }
    if (space)
        r->text[at++] = ' ';
    memcpy(r->text + at, bytes, n);
    r->text[at + n] = 0;
    if (!p->link)
        return;
    if (!r->spans || r->span[r->spans - 1].link != p->link)
        r->span[r->spans++] = (web_span_t){p->link, (uint8_t)at, 0};
    r->span[r->spans - 1].to = (uint8_t)(at + n);
}

static void word_end(html_t *p)
{
    if (!p->letters)
        return;
    web_row_t *r = &p->line;
    os_font_t font = face(p->style);
    int room = ROOM - inset(p->style, p->item), wide = width(p->word, font);
    size_t n = strlen(r->text);
    /* Links that touch in the source are often set apart by the style of the site. */
    bool touch = p->link && r->spans && r->span[r->spans - 1].link != p->link &&
                 r->span[r->spans - 1].to == n;
    bool space = n && (p->gap || touch);
    /* A comma after a link may stand in the margin, so that it does not start a line. */
    int most = n && !space && p->letters == 1 ? room + 5 : room;
    bool crowded = p->link && r->spans == SPANS && r->span[SPANS - 1].link != p->link;
    if (n && (crowded || n + 1 + p->letters >= sizeof r->text ||
              width(r->text, font) + (space ? width(" ", font) : 0) + wide > most)) {
        new_line(p);
        space = false;
    }
    if (wide <= room)
        place(p, p->word, p->letters, space);
    else
        for (const char *q = p->word; *q;) {
            const char *end = next_char(q);
            size_t used = strlen(r->text), k = end - q;
            char more[8] = "";
            memcpy(more, q, k);
            if (used && width(r->text, font) + width(more, font) > room)
                new_line(p);
            place(p, q, (int)k, false);
            q = end;
        }
    p->letters = 0;
    p->gap = false;
}

static void end_line(html_t *p)
{
    word_end(p);
    new_line(p);
}

static void end_block(html_t *p)
{
    end_line(p);
    p->start = true;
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
        p->gap = true;
        if (*bytes == '\n' && (p->plain || p->pre)) {
            if (!p->line.text[0])
                p->start = true;
            new_line(p);
        }
        return;
    }
    if (p->letters + n >= (int)sizeof p->word)
        word_end(p);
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

/* The words from here on lead to `target`, or nowhere. */
static void set_link(html_t *p, const char *target)
{
    word_end(p);
    p->link = 0;
    if (!target)
        return;
    int len = (int)strlen(target) + 1;
    if (p->saved + len <= LINK_SPACE) {
        p->link = (uint16_t)(p->saved + 1);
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
        char value[ADDRESS], url[ADDRESS], alt[ADDRESS];
        if (pic) {
            /* An empty description marks an image that only decorates. */
            *alt = 1;
            if (!attr(at + n, "alt", alt, sizeof alt)) {
                if (!*alt)
                    return;
                strcpy(alt, T(PICTURE));
            }
            if (p->link) {
                phrase(p, alt);
                return;
            }
        }
        if (close) {
            if (!strcmp(tag, "a"))
                set_link(p, NULL);
            return;
        }
        if (p->overflow || !attr(at + n, pic ? "src" : "href", value, sizeof value) ||
            !address(url, p->base, value))
            return;
        if (!strcmp(tag, "base"))
            strcpy(p->base, url);
        else if (pic) {
            uint8_t style = p->style;
            end_line(p);
            p->style = IMAGE_TEXT;
            set_link(p, url);
            phrase(p, alt);
            set_link(p, NULL);
            end_line(p);
            p->style = style;
        } else
            set_link(p, url);
        return;
    }
    if (n == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6') {
        end_block(p);
        if (!close && tag[1] == '1')
            p->heading = p->page->count;
        p->style = close ? BODY_TEXT : tag[1] < '3' ? TITLE_TEXT : HEADING_TEXT;
        /* A heading holds on to its text. */
        p->start = !close;
        return;
    }
    if (!strcmp(tag, "li")) {
        end_line(p);
        p->item = p->bullet = !close;
        return;
    }
    static const char *const lines[] = {"br", "div", "tr", "dt",   "dd",
                                        "nav", "form", "option", "figcaption"};
    for (unsigned i = 0; i < sizeof lines / sizeof *lines; i++)
        if (!strcmp(tag, lines[i])) {
            /* An empty box in a table does not part a number from its title. */
            if (p->cell && !p->letters && !strcmp(tag, "div"))
                return;
            end_line(p);
            return;
        }
    static const char *const blocks[] = {"p",    "ul",     "ol",    "dl",         "table",
                                         "hr",   "main",   "pre",   "blockquote", "section",
                                         "aside", "header", "footer", "article",   "figure"};
    for (unsigned i = 0; i < sizeof blocks / sizeof *blocks; i++)
        if (!strcmp(tag, blocks[i])) {
            end_block(p);
            if (tag[1] == 'l')
                p->item = p->bullet = false;
            else if (!strcmp(tag, "pre"))
                p->pre = !close;
            else if (!strcmp(tag, "main") && !close && !p->main) {
                p->main = true;
                p->page->body = p->heading = p->page->count;
            } else if (tag[0] == 'p' && !tag[1]) {
                /* Lists of languages and sections can come first even in the main part. The page
                 * opens at the first paragraph of some length, with its heading if that is near. */
                int row = p->page->count;
                if (p->main && !p->found_body && row - p->paragraph > 1 && p->paragraph) {
                    p->found_body = true;
                    p->page->body = p->paragraph - p->heading < VISIBLE ? p->heading : p->paragraph;
                }
                p->paragraph = close ? 0 : row;
            }
            return;
        }
    /* Cells and choices stand apart even without a space in the source. */
    if (!strcmp(tag, "td") || !strcmp(tag, "th") || !strcmp(tag, "button")) {
        word_end(p);
        p->gap = true;
        p->cell = tag[0] == 't';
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
            p->style = HEADING_TEXT;
            set_link(p, url);
            phrase(p, *p->label ? p->label : site(url));
            set_link(p, NULL);
            end_line(p);
            p->style = NOTE_TEXT;
            url[8 + strcspn(url + 8, "/?")] = 0;
            phrase(p, site(url));
            end_block(p);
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
    if (p->page->clipped) {
        p->closing = true;
        p->link = 0;
        p->style = NOTE_TEXT;
        phrase(p, T(CLIPPED));
        end_line(p);
    }
    drain(p);
    return !p->error && (!p->saved || os_write(p->page->file, p->links, p->saved));
}
