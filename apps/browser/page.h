#pragma once
#include "css.h"
#include "form.h"
#include "json.h"
#include "picture_size.h"

/* A page is a temporary file: rows of a fixed width, the addresses they lead to and a table of the
 * pictures that have room among the rows. The pictures themselves follow while somebody reads. Back
 * needs no new request, even on a large page. */
enum { VISIBLE = 6, MAX_ROWS = 8192, BATCH = 16, SPANS = 5, PARTS = 8 };
/* Without colours of its own a page is white paper. */
enum { PAPER = 0xf7f7f8 };
/* Style sheets of a page, and the widest number that stands beside a text, in pixels. */
enum { SHEETS = 4, FLOAT_WIDE = 64 };
/* Scripts of a page that have an address of their own. */
enum { SCRIPTS = 24 };
/* Addresses of pictures and the icon may use what the links leave. */
enum { LINK_SPACE = 28032, ADDRESS_SPACE = LINK_SPACE + 1536 };
enum { INDENT = 11, IMAGE_INDENT = 18 }; /* Pixels. */
/* FIELD_TEXT: a field of a form, as wide as the page. */
enum { BODY_TEXT, NOTE_TEXT, HEADING_TEXT, TITLE_TEXT, IMAGE_TEXT, FIELD_TEXT };
/* A box to tick with the room after it, and the room on both sides of the words of a button. */
enum { BOX_W = 15, BUTTON_PAD = 7 };
/* A page gets room for so many pictures, half of them before its text starts. The others are links.
 * With `BESIDE` pixels left next to a picture its description stands there. */
enum { PICTURES = 24, BESIDE = 90, BESIDE_GAP = 8 };
/* A page with fewer letters than `BARE` and with scripts is taken for an empty frame. */
enum { BARE = 200, EMPTY_FRAME = 40, ARTICLE_ROWS = MAX_ROWS / 2 };
/* Words for sheets and rules of a page that is looked through, see lay_survey(). */
enum { SHEET_WORDS = (SHEETS * ADDRESS + 3) / 4, RULE_WORDS = 2048 };
enum { SURVEY_WORDS = SHEET_WORDS + RULE_WORDS };
enum { DESCRIBED = 124, ABOUT = 480, VALUE_MAX = 1100, TAG_MAX = 2560 };

typedef struct {
    uint16_t link;    /* offset plus one */
    uint8_t from, to; /* bytes of the text */
} web_span_t;

/* A picture takes several rows. The first span of each has its link and no text. */
typedef struct {
    uint32_t source; /* Where it begins in the HTML, to find the place again in another look. */
    web_span_t span[SPANS];
    uint8_t tone[SPANS], look; /* Of each span and of the rest, in a page with its own colours. */
    uint16_t ground;
    uint8_t style, spans;
    bool start : 1, item : 1, bullet : 1; /* start: a block begins, so it gets room above */
    bool ruled : 1;                       /* A line goes between this row and the one above. */
    uint8_t align : 2;
    uint8_t picture, part, left; /* Its number plus one, which of its rows, where text starts. */
    char text[90];
} web_row_t;
_Static_assert(sizeof(web_row_t) == 128, "four rows in a sector of the card");

/* STALE: a drawing that is there, but was made for a background of another colour. */
enum { WAITING, LEFT_OUT, STALE, PHOTO, DRAWING };
typedef struct {
    uint32_t name; /* Of its address, to know it again in another look of the page. */
    uint32_t file; /* Its place in the file of the page, once it is there. The pixels follow. */
    uint32_t size : 20, rows : 4, state : 3;
    uint16_t address, row; /* address: offset plus one. row: the first of its rows. */
    uint16_t paper;
    uint8_t w, h;
} web_picture_t;

typedef struct {
    uint16_t from, rows;
} web_part_t;

typedef struct {
    /* One look of the page, up to `pictures`. Its file has room for that of the other one. */
    uint32_t rows, links, table; /* Where its rows begin, its addresses and its pictures. */
    web_part_t part[PARTS];      /* The rows as they are read, from top to bottom. */
    int count, body;             /* body: where the text starts, after the menus of a site */
    uint16_t icon;               /* Where the one of the site is. */
    uint8_t pictures;
    uint8_t w, h;  /* Of a picture that is open alone. */
    uint16_t link; /* The selected one, or 0. */
    int top;
    os_file_t *file;
    /* Where its HTML begins in the file, where that ends and the map of its names follows, and
     * where the next thing goes. */
    uint32_t source, map, end;
    uint32_t spent; /* Bytes of pictures that came. */
    bool image, clipped, search;
    bool scripted;    /* It has scripts that did not run. */
    bool still;       /* Nothing more is asked for, no pictures and no sheets. */
    uint8_t serial;   /* Tells pages apart for what was typed, and is the same in both looks. */
    uint16_t sent_by; /* The button that sent a form to get this page, or 0. */
    /* worn: in its own colours now. vain: they make no difference so far. cut: too long to have all
     * of its HTML. */
    bool styled : 1, worn : 1, vain : 1, cut : 1;
    uint8_t known
        : 2; /* The looks that the file has, a bit for the plain one and one for the other. */
    /* Style sheets it names, those asked for, those that came and how many of them its look has. */
    uint8_t sheets : 4, got : 4, arrived : 4, with : 4;
    /* See scripts.h. frame: too few letters for a page. rounds: how often the scripts ran. named
     * and asked: scripts with an address, and how many of those were asked for. */
    uint8_t frame : 1, run : 2, rounds : 2;
    uint8_t letters, named, asked; /* letters: 255 for more. */
    uint32_t code;                 /* Bytes of scripts and data that came. */
    uint32_t seed, born; /* What the scripts take for chance and for the time when they began. */
    char url[ADDRESS], title[80]; /* Last, see past_t. */
} web_page_t;

/* A page behind the open one. Its address and title wait at the end of its file. */
typedef struct {
    _Alignas(web_page_t) char page[offsetof(web_page_t, url)];
} past_t;

/* How the next words look. */
typedef struct {
    uint16_t link; /* or 0 */
    uint8_t style;
    bool start, item, bullet;
} manner_t;

/* The form being read, see form_read.h. `link`, `select`, `begun`, `waits` and `spare` are places
 * of records plus one. */
typedef struct {
    uint16_t link, select, begun;  /* begun: the last one. */
    uint16_t waits, spare;         /* A button without words yet, and one that the page hides. */
    uint16_t text, fields, number; /* number: of the last control on the page. */
    char catches;                  /* The control whose words come now. */
    uint8_t match, look;
    bool button, seen, full, gap;
    bool raw;   /* In a <textarea>, where only its own end is a tag. */
    bool muted; /* The page hides the control. */
    bool cut;   /* The tag being read is not whole. */
} form_state_t;

/* A description waits for the words after it, which often say the same. */
typedef enum { NOTHING, UNDER_PICTURE, AS_NOTE, AS_WORDS } hold_t;

typedef struct {
    web_page_t *page;
    char base[ADDRESS];
    int saved, pending,
        written; /* Bytes of `links`, rows that wait for the card and those there. */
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
    /* Its value being read: where it starts, where the best of a list ends and what that costs.
     * WHOLE: a form sends it, so a part of it is worth nothing. */
    enum { DROP, KEEP, CHOOSE, WHOLE } worth;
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
    /* For a page in its own colours. position: in the source, word_at: where the word began. */
    css_t *css;
    uint32_t position, word_at;
    uint32_t placed, row_at;        /* Words so far, and when a row of a table began. */
    uint32_t shown;                 /* Letters that are not hidden. */
    int wide, float_from;           /* Pixels of the line, and the row where something floats. */
    uint8_t look, sheets, named;    /* look: of the word. named: scripts with an address. */
    bool survey;                    /* Only look for names and sheets. */
    bool fitting;                   /* Only find out which rules the page needs. */
    bool sheet;                     /* In a <style> that counts. */
    bool dressed;                   /* The page says something about its look. */
    bool glue;                      /* After a number that floats beside the text that follows. */
    bool apart, ruled, near, roomy; /* What the next word brings with it. */
    css_box_t held;                 /* Around the picture whose description waits. */
    bool lent;                      /* It is laid out now. */
    form_state_t form;
    /* Last, because the style sheets are read here before the first link needs the room. */
    union {
        char links[ADDRESS_SPACE];
        struct {
            uint8_t map[CSS_MAP];
            union {
                char sheet[SHEETS][ADDRESS];
                uint32_t pool[(ADDRESS_SPACE - CSS_MAP) / sizeof(uint32_t)];
                struct { /* Behind what lay_survey() uses of the pool. */
                    uint32_t used[SURVEY_WORDS];
                    char script[SCRIPTS][ADDRESS];
                };
            };
        } desk;
    };
} html_t;

static os_font_t face(int style)
{
    return style == TITLE_TEXT     ? Medium
           : style == HEADING_TEXT ? SmallB
           : style == NOTE_TEXT    ? Caption
                                   : Small;
}

/* Bytes of the control of a form that starts at `s`, or 0 for words. */
static int control_bytes(const char *s)
{
    int mark = (unsigned char)*s, n = 0;
    if (!mark || mark > IS_BUTTON || (mark > IS_CHOSEN && mark < IS_BUTTON))
        return 0;
    if (mark == IS_BUTTON)
        return (int)strcspn(s, (char[]){IS_ROOM, 0}) + (strchr(s, IS_ROOM) != NULL);
    while (s[n] && (mark < IS_OFF || n < 1 + DIGITS))
        n++;
    return n;
}

/* Pixels of a part of a row. A control is drawn, so it has a width of its own. */
static int text_width(os_font_t font, const char *s, int n)
{
    int w = 0;
    for (int k; n > 0; s += k, n -= k) {
        k = control_bytes(s);
        if (!k) {
            for (k = 1; k < n && ((unsigned char)s[k] > IS_BUTTON || !control_bytes(s + k));)
                k++;
            w += gfx_text_width(os_font(font), s, k, 0);
        } else
            w += *s == IS_BUTTON && k > 2
                     ? gfx_text_width(os_font(font), s + 1, k - 2, 0) + 2 * BUTTON_PAD
                 : *s < IS_OFF ? LINE_W
                               : BOX_W;
    }
    return w;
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
    uint32_t at = p->page->rows + (uint32_t)p->written * sizeof(web_row_t);
    if (p->pending && !p->error &&
        (!os_seek(p->page->file, at) ||
         !os_write(p->page->file, p->rows, p->pending * sizeof(web_row_t))))
        p->error = true;
    p->written += p->pending;
    p->pending = 0;
}

/* The tag around the words, or the bare page for those that are not from its text. */
static const css_box_t *around(const html_t *p)
{
    return p->telling || p->closing ? p->css->box : p->lent ? &p->held : css_top(p->css);
}

/* Whether the words and breaks of the page do not count now. */
static bool muted(const html_t *p)
{
    return p->css && p->css->mute && !p->telling && !p->closing && !p->lent;
}

static os_font_t look_face(int face)
{
    static const uint8_t faces[] = {Small, SmallB, Caption, CaptionB, Medium};
    return faces[face];
}

/* How the next word looks. What the browser adds to a picture is small, as in a plain page. */
static void dip(html_t *p)
{
    if (!p->css)
        return;
    css_box_t b = *around(p);
    p->look = p->telling || p->closing ? 0 : b.look;
    if (p->as.style == NOTE_TEXT && !(b.value & CSS_SIZE)) {
        b.value |= CSS_SMALL;
        p->look = css_look(p->css, &b, p->css->looks[b.look].flags & CSS_LINK);
    }
}

static os_font_t word_face(const html_t *p)
{
    return p->css ? look_face(p->css->looks[p->look].face) : face(p->as.style);
}

/* Pixels for text in the line that is next. */
static int line_room(const html_t *p)
{
    return LINE_W - (p->left ? p->left : inset(p->as.style, p->as.item));
}

static void begin_line(html_t *p)
{
    web_row_t *r = &p->line;
    r->style = p->as.style;
    r->item = p->as.item;
    r->bullet = p->as.bullet;
    r->start = p->as.start && !p->part;
    r->source = p->letters ? p->word_at : p->position;
    p->as.start = p->as.bullet = false;
    if (p->css) {
        const css_box_t *b = around(p);
        r->ground = b->ground;
        r->align = b->value / CSS_CENTER & 3;
        if (!p->part) {
            r->start = r->start || p->roomy;
            r->ruled = p->ruled && p->page->count;
            p->roomy = p->ruled = false;
        }
    }
    if (p->open) {
        r->picture = p->open;
        r->part = p->part;
        r->left = p->left;
        r->span[r->spans++] = (web_span_t){p->open_link, 0, 0};
    }
}

static void push_line(html_t *p)
{
    web_row_t *r = &p->line;
    for (int i = 0; i < r->spans && !r->look; i++)
        r->look = r->tone[i];
    if (p->page->count >= MAX_ROWS && !p->closing)
        p->page->clipped = true;
    else if (!p->error) {
        p->rows[p->pending++] = *r;
        p->page->count++;
        if (p->pending == BATCH)
            drain(p);
    }
    *r = (web_row_t){0};
    p->wide = 0;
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

/* The colours of a word that was just placed. A row has those of its first words, and others take
 * a span. Without a free one they stay as the rest of the row. */
static void colour(html_t *p, int at, int spaces, int n)
{
    web_row_t *r = &p->line;
    uint16_t link = p->as.link;
    if (at && r->align != (around(p)->value / CSS_CENTER & 3))
        r->align = 0; /* Cells of a table side by side. */
    p->wide += text_width(word_face(p), r->text + at, n + spaces);
    p->glue = p->roomy = false;
    p->placed++;
    if (!link && !r->look)
        r->look = p->look;
    int last = r->spans - 1;
    bool same =
        last >= 0 && r->span[last].to && r->span[last].link == link && r->tone[last] == p->look;
    bool on = same && r->span[last].to == at;
    if (link ? !same && r->spans < SPANS : r->look != p->look && !on && r->spans < SPANS) {
        last = r->spans++;
        r->span[last] = (web_span_t){.link = link, .from = (uint8_t)(at + spaces)};
        r->tone[last] = p->look;
    } else if (last < 0 || !r->span[last].to || (!link && !on))
        return;
    r->span[last].to = (uint8_t)(at + spaces + n);
}

/* Put bytes at the end of the line and stretch the link they belong to. */
static void place(html_t *p, const char *bytes, int n, int spaces)
{
    web_row_t *r = &p->line;
    int at = (int)strlen(r->text), before = at;
    p->cell = false;
    if (!at)
        begin_line(p);
    for (int i = 0; i < spaces; i++)
        r->text[at++] = ' ';
    memcpy(r->text + at, bytes, n);
    r->text[at + n] = 0;
    if (p->css) {
        colour(p, before, spaces, n);
        return;
    }
    if (!p->as.link)
        return;
    if (!r->spans || r->span[r->spans - 1].link != p->as.link || !r->span[r->spans - 1].to)
        r->span[r->spans++] = (web_span_t){p->as.link, (uint8_t)at, 0};
    r->span[r->spans - 1].to = (uint8_t)(at + n);
}

/* Pixels of text from byte `from` of the line on. */
static int line_width(const html_t *p, int from)
{
    const web_row_t *r = &p->line;
    int w = 0, size = (int)strlen(r->text);
    if (!p->css)
        return text_width(face(p->as.style), r->text + from, size - from);
    for (int i = 0; i <= r->spans && from < size; i++) {
        int edge = i < r->spans ? r->span[i].from : size, to = i < r->spans ? r->span[i].to : size;
        if (edge > from) {
            w += text_width(look_face(p->css->looks[r->look].face), r->text + from, edge - from);
            from = edge;
        }
        if (to > from) {
            w += text_width(look_face(p->css->looks[r->tone[i]].face), r->text + from, to - from);
            from = to;
        }
    }
    return w;
}

/* A new line before a word that follows without a space. What it holds on to, such as the bracket
 * before a link, goes along. */
static void carry(html_t *p, int wide)
{
    web_row_t *r = &p->line, was = *r;
    const char *space = strrchr(r->text, ' ');
    int cut = space ? (int)(space - r->text) + 1 : 0, tail = (int)strlen(r->text) - cut;
    int moved = cut ? line_width(p, cut) : 0;
    if (!cut || moved + wide > line_room(p) || tail + p->letters + 2 >= (int)sizeof r->text) {
        new_line(p);
        return;
    }
    while (cut && r->text[cut - 1] == ' ')
        cut--;
    r->text[cut] = 0;
    r->spans = 0;
    for (int i = 0; i < was.spans; i++)
        if (!was.span[i].to || was.span[i].from < cut) {
            r->span[r->spans] = was.span[i];
            r->tone[r->spans++] = was.tone[i];
            if (was.span[i].to > cut)
                r->span[i].to = (uint8_t)cut;
        }
    new_line(p);
    begin_line(p);
    r->style = was.style;
    r->look = was.look;
    cut = (int)(space - r->text) + 1;
    memcpy(r->text, was.text + cut, (size_t)tail + 1);
    for (int i = 0; i < was.spans && r->spans < SPANS; i++) {
        web_span_t s = was.span[i];
        if (s.to <= cut)
            continue;
        s.from = (uint8_t)(s.from > cut ? s.from - cut : 0);
        s.to = (uint8_t)(s.to - cut);
        r->tone[r->spans] = was.tone[i];
        r->span[r->spans++] = s;
    }
    p->wide = moved;
}

static bool letter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c & 128;
}

static void word_end(html_t *p)
{
    if (!p->letters)
        return;
    dip(p);
    web_row_t *r = &p->line;
    os_font_t font = word_face(p);
    int wide = width(p->word, font), room = line_room(p);
    size_t n = strlen(r->text);
    /* Links that touch in the source are often set apart by the style of the site. */
    const web_span_t *before = r->spans ? &r->span[r->spans - 1] : NULL;
    bool touch =
        p->as.link && before && before->link && before->link != p->as.link && before->to == n;
    int spaces = !n || !(p->gap || touch) ? 0 : p->apart ? 2 : 1;
    int used = p->css ? p->wide : line_width(p, 0);
    /* The margin between two words is all that parts them in some menus. */
    if (p->near && n && !spaces && letter(r->text[n - 1]) && letter(*p->word))
        spaces = 1;
    p->near = false;
    /* A comma after a link may stand in the margin, so that it does not start a line. */
    int most = n && !spaces && p->letters == 1 ? room + 5 : room;
    bool crowded = p->as.link && r->spans == SPANS && before->link != p->as.link;
    if (n && (crowded || n + 2 + p->letters >= sizeof r->text ||
              used + spaces * width(" ", font) + wide > most)) {
        if (spaces)
            new_line(p);
        else
            carry(p, wide);
        spaces = 0;
        room = line_room(p); /* The line under a picture is a longer one. */
    }
    if (wide <= room)
        place(p, p->word, p->letters, spaces);
    else
        for (const char *q = p->word; *q;) {
            const char *end = next_char(q);
            size_t k = end - q;
            char more[8] = "";
            memcpy(more, q, k);
            used = p->css ? p->wide : line_width(p, 0);
            if (*r->text && used + width(more, font) > line_room(p))
                new_line(p);
            place(p, q, (int)k, 0);
            q = end;
        }
    p->letters = 0;
    p->gap = p->apart = false;
}

/* Whether the line goes on after a tag that would end it: behind a number that floats beside the
 * text that follows. */
static bool goes_on(html_t *p)
{
    word_end(p);
    p->gap = p->gap || p->glue;
    return p->glue;
}

static void end_line(html_t *p)
{
    if (!goes_on(p))
        new_line(p);
}

static void end_block(html_t *p)
{
    if (goes_on(p))
        return;
    new_line(p);
    p->as.start = true;
}

/* Nothing floats beside a picture of the page. */
static void break_line(html_t *p)
{
    word_end(p);
    p->glue = false;
    new_line(p);
}

static void phrase(html_t *p, const char *s);

/* The rows that a picture still has to get, and room before what follows. */
static void end_picture(html_t *p)
{
    if (!p->framing)
        return;
    break_line(p);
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
    bool lent = p->lent;
    p->lent = p->css;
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
    p->lent = lent;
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
    if (p->css) {
        /* A note that leads nowhere does not look like the link around its picture. */
        const css_box_t *b = css_top(p->css);
        while (hold != AS_WORDS && b > p->css->box && p->css->looks[b->look].flags & CSS_LINK)
            b--;
        p->held = *b;
    }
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

static bool form_catches(html_t *p, const char *bytes, int n);

static void character(html_t *p, const char *bytes, int n)
{
    if ((p->survey && !p->fitting) || (p->form.catches && !p->telling && form_catches(p, bytes, n)))
        return;
    if (p->fitting) {
        if (!p->title && (unsigned char)*bytes > ' ')
            ++*(p->css->mute ? &p->css->hidden : &p->shown);
        return;
    }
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
    if (muted(p))
        return;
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
    if (!p->letters)
        p->word_at = p->position;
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
