#pragma once
#include "json.h"
#include "picture_size.h"
#include "url.h"

/* A page is a temporary file: rows of a fixed width, the addresses they lead to and a table of the
 * pictures that have room among the rows. The pictures themselves follow while somebody reads. Back
 * needs no new request, even on a large page. */
enum { VISIBLE = 6, MAX_ROWS = 8192, BATCH = 16, SPANS = 4, PARTS = 8 };
/* Addresses of pictures and the icon may use what the links leave. */
enum { LINK_SPACE = 28672, ADDRESS_SPACE = LINK_SPACE + 1536 };
enum { INDENT = 11, IMAGE_INDENT = 18 }; /* Pixels. */
enum { BODY_TEXT, NOTE_TEXT, HEADING_TEXT, TITLE_TEXT, IMAGE_TEXT };
/* A page gets room for so many pictures, half of them before its text starts. The others are links.
 * With `BESIDE` pixels left next to a picture its description stands there. */
enum { PICTURES = 24, BESIDE = 90, BESIDE_GAP = 8 };
/* A page with fewer letters than `BARE` and with scripts is taken for an empty frame. */
enum { BARE = 200, EMPTY_FRAME = 40, ARTICLE_ROWS = MAX_ROWS / 2 };
enum { DESCRIBED = 124, ABOUT = 480, VALUE_MAX = 900, TAG_MAX = 2560 };

typedef struct {
    uint16_t link;    /* offset plus one */
    uint8_t from, to; /* bytes of the text */
} web_span_t;

/* A picture takes several rows. The first span of each has its link and no text. */
typedef struct {
    web_span_t span[SPANS];
    uint8_t style, spans;
    bool start : 1, item : 1, bullet : 1; /* start: a block begins, so it gets room above */
    uint8_t picture, part, left; /* Its number plus one, which of its rows, where text starts. */
    char text[106];
} web_row_t;
_Static_assert(sizeof(web_row_t) == 128, "four rows in a sector of the card");

enum { WAITING, LEFT_OUT, PHOTO, DRAWING };
typedef struct {
    uint32_t pixels, file, size; /* Places in the file of the page, once it is there. */
    uint16_t address, row;       /* address: offset plus one. row: the first of its rows. */
    uint8_t w, h, rows, state;
} web_picture_t;

typedef struct {
    uint16_t from, rows;
} web_part_t;

typedef struct {
    os_file_t *file;
    char url[ADDRESS], title[80];
    int count, top, body;       /* body: where the text starts, after the menus of a site */
    uint32_t links, table, end; /* Where the rows end, the addresses end and the next byte goes. */
    uint32_t spent;             /* Bytes of pictures that came. */
    web_part_t part[PARTS];     /* The rows as they are read, from top to bottom. */
    uint16_t link, icon;    /* link: the selected one, or 0. icon: where the one of the site is. */
    uint8_t pictures, w, h; /* w, h: of a picture that is open alone. */
    bool image, clipped, search, scripts, still; /* still: no more pictures are asked for. */
} web_page_t;

/* How the next words look. */
typedef struct {
    uint16_t link; /* or 0 */
    uint8_t style;
    bool start, item, bullet;
} manner_t;

/* A description waits for the words after it, which often say the same. */
typedef enum { NOTHING, UNDER_PICTURE, AS_NOTE, AS_WORDS } hold_t;

typedef struct {
    web_page_t *page;
    char base[ADDRESS], links[ADDRESS_SPACE];
    int saved, pending; /* Bytes of `links`, and rows that wait for the card. */
    web_row_t rows[BATCH], line;
    bool error, closing, plain; /* plain: text/plain, without tags. */
    /* The words being read. */
    manner_t as;
    char word[93], partial[5], entity[18];
    int letters, used, need, entity_size;
    bool gap, cell, pre, title, space; /* cell: a cell without a word so far */
    /* The tag being read. */
    char tag[TAG_MAX], quote;
    int tag_size;
    bool inside, comment;
    uint8_t hidden; /* Inside of this tag plus one, which has no text. */
    /* Its value being read: where it starts, where the best of a list ends and what that costs. */
    enum { DROP, KEEP, CHOOSE } worth;
    int value, kept, cheapest;
    bool cut;
    /* Where the page begins to be worth reading: the rows at which the last paragraph and title
     * started, the rows of pictures since the title, the rows after the first and the last title.
     */
    bool main, found_body, lifted, nav, noscript;
    int main_from, paragraph, heading, between, headed, heading_end;
    web_part_t lead; /* The first picture since the title. */
    /* A result of a search. `found` is also the best address of a picture, and `best` its cost. */
    json_t json;
    char found[ADDRESS], label[160];
    bool list, too_long;
    int best;
    /* Pictures. open: the one that still gets rows, part: the next of them, left: where text starts
     * beside it. framing: one is not finished. last: one more than the row after it. */
    web_picture_t table[PICTURES];
    bool sources, unreadable, caption, framing;
    uint8_t open, part, left;
    uint16_t open_link;
    int last;
    /* The description that waits, and how much of it the words have repeated so far. */
    hold_t hold;
    char alt[DESCRIBED];
    int same;
    bool spaced, weak; /* weak: it only says that there is a picture. */
    /* What a page says about itself, for when it has nothing else. */
    char about[ABOUT], headline[160], cover[ADDRESS], icon[ADDRESS], markup[4];
    uint16_t cover_w, cover_h;
    int icon_cost, markup_size;
    unsigned read; /* Letters that somebody can read. */
    bool scripted, data, telling, headline_done, is_article;
    manner_t before, outside; /* As it was before the article and outside of a caption. */
    web_part_t article;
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
    } names[] = {
        {"amp", '&'},    {"quot", '"'},   {"lt", '<'},     {"gt", '>'},      {"apos", '\''},
        {"nbsp", ' '},   {"ndash", 8211}, {"mdash", 8212}, {"hellip", 8230}, {"mldr", 8230},
        {"rsquo", '\''}, {"lsquo", '\''}, {"rdquo", '"'},  {"ldquo", '"'},   {"bdquo", 8222},
        {"laquo", 171},  {"raquo", 187},  {"bull", 8226},  {"middot", 183},  {"times", 215},
        {"copy", 169},   {"deg", 176},    {"euro", 8364},  {"oacute", 243},  {"Oacute", 211}};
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

static void begin_line(html_t *p)
{
    web_row_t *r = &p->line;
    r->style = p->as.style;
    r->item = p->as.item;
    r->bullet = p->as.bullet;
    r->start = p->as.start && !p->part;
    p->as.start = p->as.bullet = false;
    if (p->open) {
        r->picture = p->open;
        r->part = p->part;
        r->left = p->left;
        r->span[r->spans++] = (web_span_t){p->open_link, 0, 0};
    }
}

static void push_line(html_t *p)
{
    if (p->page->count >= MAX_ROWS && !p->closing)
        p->page->clipped = true;
    else if (!p->error) {
        p->rows[p->pending++] = p->line;
        p->page->count++;
        if (p->pending == BATCH)
            drain(p);
    }
    p->line = (web_row_t){0};
    if (p->open && ++p->part == p->table[p->open - 1].rows)
        p->open = p->part = p->left = 0;
}

/* A row with nothing but its part of the picture. A bullet waits for words. */
static void picture_row(html_t *p)
{
    bool bullet = p->as.bullet;
    p->as.bullet = false;
    begin_line(p);
    push_line(p);
    p->as.bullet = bullet;
}

static void new_line(html_t *p)
{
    if (p->line.text[0])
        push_line(p);
}

/* Put bytes at the end of the line and stretch the link they belong to. */
static void place(html_t *p, const char *bytes, int n, bool space)
{
    web_row_t *r = &p->line;
    int at = (int)strlen(r->text);
    p->cell = false;
    if (!at)
        begin_line(p);
    if (space)
        r->text[at++] = ' ';
    memcpy(r->text + at, bytes, n);
    r->text[at + n] = 0;
    if (!p->as.link)
        return;
    if (!r->spans || r->span[r->spans - 1].link != p->as.link || !r->span[r->spans - 1].to)
        r->span[r->spans++] = (web_span_t){p->as.link, (uint8_t)at, 0};
    r->span[r->spans - 1].to = (uint8_t)(at + n);
}

static void word_end(html_t *p)
{
    if (!p->letters)
        return;
    web_row_t *r = &p->line;
    os_font_t font = face(p->as.style);
    int wide = width(p->word, font);
    size_t n = strlen(r->text);
    /* Links that touch in the source are often set apart by the style of the site. */
    bool touch = p->as.link && r->spans && r->span[r->spans - 1].link != p->as.link &&
                 r->span[r->spans - 1].to == n;
    bool space = n && (p->gap || touch);
    int room = LINE_W - (p->left ? p->left : inset(p->as.style, p->as.item));
    /* A comma after a link may stand in the margin, so that it does not start a line. */
    int most = n && !space && p->letters == 1 ? room + 5 : room;
    bool crowded = p->as.link && r->spans == SPANS && r->span[SPANS - 1].link != p->as.link;
    if (n && (crowded || n + 1 + p->letters >= sizeof r->text ||
              width(r->text, font) + (space ? width(" ", font) : 0) + wide > most)) {
        new_line(p);
        space = false;
        /* The line under a picture is a longer one. */
        room = LINE_W - (p->left ? p->left : inset(p->as.style, p->as.item));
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
    p->as.start = true;
}

static void phrase(html_t *p, const char *s);

/* The rows that a picture still has to get, and room before what follows. */
static void end_picture(html_t *p)
{
    if (!p->framing)
        return;
    end_line(p);
    while (p->open)
        picture_row(p);
    p->framing = false;
    int rows = p->page->count - p->table[p->page->pictures - 1].row;
    p->last = p->page->count + 1;
    p->between += rows;
    if (p->paragraph)
        p->paragraph += rows;
    const web_picture_t *v = &p->table[p->page->pictures - 1];
    if (!p->lead.rows && p->heading_end && !p->found_body && v->rows >= SHOWN_ROWS - 1)
        p->lead = (web_part_t){v->row, (uint16_t)rows};
    p->as.start = true;
}

/* What nobody can see is worth a line at most. */
static void one_line(char *text, os_font_t font, int room)
{
    size_t n = strlen(text), take = gfx_text_fit(os_font(font), text, n, 0, room);
    if (take == n)
        return;
    take = gfx_text_fit(os_font(font), text, n, 0, room - width("…", font));
    while (take && text[take - 1] == ' ')
        take--;
    strcpy(text + take, "…");
}

/* Lay out the description that waits, then the words that had begun to repeat it. */
static void settle(html_t *p)
{
    char text[DESCRIBED];
    hold_t hold = p->hold;
    int same = p->same;
    bool spaced = p->spaced;
    p->hold = NOTHING;
    p->same = 0;
    if (hold) {
        memcpy(text, p->alt, sizeof text);
        if (hold == AS_WORDS) {
            phrase(p, text);
            word_end(p);
            p->gap = true;
        } else {
            manner_t was = p->as;
            bool note = hold == AS_NOTE;
            if (note)
                one_line(text, face(IMAGE_TEXT), LINE_W - IMAGE_INDENT);
            /* The first row of a picture has the room above, not the line under it. */
            p->as = (manner_t){.style = note ? IMAGE_TEXT : NOTE_TEXT,
                               .start = note ? was.start : p->open != 0,
                               .bullet = note};
            bool caption = p->caption;
            p->caption = true; /* These words belong to the picture. */
            phrase(p, text);
            end_line(p);
            p->caption = caption;
            p->as = was;
            p->as.start = false;
            if (note)
                p->last = p->page->count + 1;
        }
    }
    end_picture(p);
    if (same) {
        text[same] = 0;
        phrase(p, text);
        if (spaced) {
            word_end(p);
            p->gap = true;
        }
    }
}

static void wait_with(html_t *p, hold_t hold, const char *text)
{
    p->hold = hold;
    p->same = 0;
    p->weak = false;
    copy_text(p->alt, sizeof p->alt, text);
}

/* A picture waits for its description and that for the words around it. True when these bytes only
 * repeat it so far. */
static bool repeats(html_t *p, const char *bytes, int n)
{
    if (p->caption || p->weak) { /* The words are the better description. */
        p->hold = NOTHING;
        p->weak = false;
        return false;
    }
    const char *next = p->alt + p->same;
    next += strspn(next, " ");
    if (!p->hold || strncmp(next, bytes, n)) {
        settle(p);
        return false;
    }
    p->same = (int)(next + n - p->alt);
    p->spaced = false;
    if (!next[n + strspn(next + n, " ")]) {
        char text[DESCRIBED];
        memcpy(text, p->alt, sizeof text);
        p->hold = NOTHING;
        p->same = 0;
        end_picture(p);
        phrase(p, text);
    }
    return true;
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
        p->spaced = p->same > 0;
        if (p->spaced)
            return;
        word_end(p);
        p->gap = true;
        if (*bytes == '\n' && (p->plain || p->pre)) {
            if (!p->line.text[0])
                p->as.start = true;
            new_line(p);
        }
        return;
    }
    if ((p->hold || p->framing) && repeats(p, bytes, n))
        return;
    if (!p->nav && !p->noscript && !p->telling)
        p->read++;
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

/* Returns the place of an address plus one, or 0 without room for it. */
static uint16_t keep_address(html_t *p, const char *url, int space)
{
    int len = (int)strlen(url) + 1, at = p->saved;
    if (at + len > space)
        return 0;
    memcpy(p->links + at, url, len);
    p->saved += len;
    return (uint16_t)(at + 1);
}

/* The words from here on lead to `target`, or nowhere. */
static void set_link(html_t *p, const char *target)
{
    word_end(p);
    p->as.link = target ? keep_address(p, target, LINK_SPACE) : 0;
    if (target && !p->as.link)
        p->page->clipped = true;
}
