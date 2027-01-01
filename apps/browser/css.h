/* The part of CSS that a page of text on a small screen can use: colours, bold, two sizes, lists,
 * alignment and what is hidden. Sheets are read byte by byte. Only the rules whose names occur in
 * the page stay in memory, and every open tag gets its style from them. That happens while nothing
 * else of the page is in memory. What came of each tag goes on a tape, and from there into the
 * page when its rows are made.
 *
 * Sheets come from strangers. Each table has a fixed size, and what does not fit is left out. */
#pragma once
#include "url.h"

enum {
    CSS_MAP = 2048, /* Bytes of the map of names. */
    CSS_DEEP = 40,
    CSS_NAMES = 176, /* Of all open tags together. */
    CSS_LOOKS = 48,
    CSS_TOKENS = 12, /* Names in one selector. */
    CSS_TEXT = 200,  /* The longest declaration. */
    CSS_NESTED = 6,
    CSS_KNOWN = 64, /* Styles that take one byte on the tape when they come again. */
    CSS_TAPE = 256, /* Bytes of it in memory. */
    /* Names compared for one page. Wikipedia takes a million, and a page made to take for ever goes
     * on without rules after this many. */
    CSS_WORK = 64000000,
};

/* What a declaration can set. */
enum {
    CSS_INK,
    CSS_PAPER,
    CSS_IS_BOLD,
    CSS_IS_UNDER,
    CSS_ALIGNS,
    CSS_SHOWS,
    CSS_IS_GHOST,
    CSS_IS_BARE,
    CSS_IS_PRE,
    CSS_SIZES,
    CSS_IS_BELOW,
    CSS_IS_ABOVE,
    CSS_IS_COLUMN,
    CSS_IS_LEFT,
    CSS_IS_ROOMY,
    CSS_IS_APART,
    CSS_PROPERTIES
};

/* The same as bits. The last ones belong to a tag and not to a declaration. */
enum {
    CSS_BOLD = 1,
    CSS_UNDER = 1 << 1,
    CSS_ALIGN = 3 << 2,
    CSS_CENTER = 1 << 2,
    CSS_RIGHT = 2 << 2,
    CSS_SHOWN = 7 << 4, /* display, 0 for what the tag does by itself. */
    CSS_NONE = 1 << 4,
    CSS_INLINE = 2 << 4,
    CSS_IN_BLOCK = 3 << 4,
    CSS_BLOCK = 4 << 4,
    CSS_FLEX = 5 << 4,
    CSS_GHOST = 1 << 7, /* visibility: hidden */
    CSS_BARE = 1 << 8,  /* A list without bullets. */
    CSS_PRE = 1 << 9,
    CSS_SIZE = 3 << 10,
    CSS_SMALL = 1 << 10,
    CSS_USUAL = 2 << 10,
    CSS_LARGE = 3 << 10,
    CSS_BELOW = 1 << 12, /* A line under the box, and one above it. */
    CSS_ABOVE = 1 << 13,
    CSS_COLUMN = 1 << 14,
    CSS_LEFT = 1 << 15,
    CSS_HEAD = 1 << 16,  /* In h1 or h2. */
    CSS_GONE = 1 << 17,  /* In something with display: none. */
    CSS_ROOMY = 1 << 18, /* Space above and below, and at the sides. */
    CSS_APART = 1 << 19,
    CSS_PASSED_ON = CSS_BOLD | CSS_UNDER | CSS_ALIGN | CSS_GHOST | CSS_BARE | CSS_PRE | CSS_SIZE |
        CSS_HEAD | CSS_GONE,
};
static const uint32_t css_bits[CSS_PROPERTIES] = {
    0,       0,        CSS_BOLD,  CSS_UNDER, CSS_ALIGN,  CSS_SHOWN, CSS_GHOST, CSS_BARE,
    CSS_PRE, CSS_SIZE, CSS_BELOW, CSS_ABOVE, CSS_COLUMN, CSS_LEFT,  CSS_ROOMY, CSS_APART,
};

/* Alpha goes from 0 to 15, and 0 is the colour of the tag around. */
typedef struct {
    uint16_t set, strong; /* A bit for each property. */
    uint32_t value : 24, ink_alpha : 4, paper_alpha : 4;
    uint16_t ink, paper; /* Last, so that a rule without colours can leave them out. */
} css_style_t;
enum { CSS_STYLE_WORDS = sizeof(css_style_t) / sizeof(uint32_t) };

/* How words look. `ink` is the one of the page, moved as far as it takes to be readable. */
typedef struct {
    uint16_t raw, paper, ink;
    uint8_t face, flags;
} css_look_t;
enum { CSS_TEXT_FACE, CSS_TEXT_BOLD, CSS_NOTE_FACE, CSS_NOTE_BOLD, CSS_TITLE_FACE };
enum { CSS_LINE = 1, CSS_LINK = 2 };

/* An open tag. `ground` is the paper of the box around the line, without that of words in it. */
typedef struct {
    uint32_t value;
    uint16_t ink, paper, ground;
    uint16_t is;
    uint8_t names, group, look;
} css_box_t;

typedef struct {
    uint32_t *pool; /* `words` of it, rules from the bottom, variables from the top. */
    const uint8_t *map;
    int words;
    css_style_t known[CSS_KNOWN];
    uint8_t tape[CSS_TAPE];
    bool (*turn)(void *context); /* Write the tape when it is full, or read the next part. */
    css_look_t looks[CSS_LOOKS];
    css_box_t box[CSS_DEEP];
    uint32_t name[CSS_NAMES];
    css_box_t tagged; /* The tag that was just opened or closed. */
    css_style_t style;
    void (*import)(void *context, const char *url);
    void *context;
    uint32_t hash, hidden, work;
    int used, rule, selector, vars, knows, taped;
    int deep, named, over, count;
    uint16_t link, dark, light, blue;
    char text[CSS_TEXT];
    int length;
    uint8_t state, back, nested, kind, letters, tokens, weight, join, last;
    char quote;
    bool comment, slash, escape, bad, begun, solid, root, full, flood;
    uint8_t opened; /* html and body, which a page may leave out. */
    bool keep;      /* Store rules, and not only variables. */
    bool leaf;      /* The open tag holds nothing and closes by itself. */
    bool mute;      /* Words and breaks do not count now. */
    bool show;      /* Show also what the page hides. */
    bool matters;   /* The style has an effect here. */
    bool replay;    /* Styles come from the tape and not from rules. */
    bool broken;    /* The card has no room for the tape. */
    bool crowded;   /* Something was left out because the pool is full. */
} css_t;

/* --- Names --- */

enum { CSS_CHILD = 1u << 31, CSS_INSIDE = 1u << 30, CSS_NAME = CSS_INSIDE - 1, CSS_ANY = 0 };

static uint32_t css_add(uint32_t h, int ch)
{
    return (h ^ (unsigned)ch) * 16777619u;
}

static uint32_t css_seal(uint32_t h)
{
    h = (h ^ h >> 17) & CSS_NAME;
    return h ? h : 1;
}

/* `kind` is t for a tag, a dot, # or a colon. Old pages mix capitals and small letters. */
static uint32_t css_hash(int kind, const char *s, size_t n)
{
    uint32_t h = css_add(2166136261u, kind);
    while (n--)
        h = css_add(h, lower((unsigned char)*s++));
    return css_seal(h);
}

static uint32_t css_literal(int kind, const char *s)
{
    return css_hash(kind, s, strlen(s));
}

static void css_mark(uint8_t *map, uint32_t hash)
{
    map[hash / 8 % CSS_MAP] |= (uint8_t)(1 << hash % 8);
}

static bool css_marked(const css_t *c, uint32_t hash)
{
    return !c->map || c->map[hash / 8 % CSS_MAP] >> hash % 8 & 1;
}

static bool css_space(int ch)
{
    return ch == ' ' || (ch >= '\t' && ch <= '\r');
}

static const char *css_skip(const char *s)
{
    while (css_space(*s))
        s++;
    return s;
}

static char *css_trim(char *s)
{
    return s + (css_skip(s) - s);
}

/* Whether a word stands in the first `n` bytes, apart from others. */
static bool css_has(const char *s, size_t n, const char *word)
{
    size_t size = strlen(word);
    for (size_t i = 0; i + size <= n; i++)
        if ((!i || strchr(" \t\r\n,", s[i - 1])) && starts(s + i, word) &&
            (i + size == n || strchr(" \t\r\n,!", s[i + size])))
            return true;
    return false;
}

static bool css_says(const char *s, const char *word)
{
    return css_has(s, strlen(s), word);
}

/* Styles for every screen. What asks for a width, paper or a dark mode is left out: it would be
 * true for a phone with fingers and scripts, where a menu hides until somebody touches it. */
static bool css_media(const char *s)
{
    s = css_skip(s);
    if (!*s)
        return true;
    for (;;) {
        size_t n = strcspn(s, ",");
        if (!memchr(s, '(', n) && !css_has(s, n, "not") &&
            (css_has(s, n, "all") || css_has(s, n, "screen")))
            return true;
        if (!s[n])
            return false;
        s += n + 1;
    }
}

/* --- Values --- */

/* The kind of a value is in its top four bits. A colour has alpha and 24 bits of RGB below, a
 * number its hundredths. */
enum { CSS_COLOUR = 1, CSS_NUMBER, CSS_PERCENT, CSS_INHERIT, CSS_LENGTH };

static unsigned css_kind(uint32_t v)
{
    return v >> 28;
}

static uint32_t css_colour(int r, int g, int b, int alpha)
{
    return (uint32_t)CSS_COLOUR << 28 | (uint32_t)alpha << 24 | (uint32_t)(r << 16 | g << 8 | b);
}

static int css_within(int v, int most)
{
    return v < 0 ? 0 : v > most ? most : v;
}

static uint32_t css_number(const char **at)
{
    const char *s = *at;
    bool minus = *s == '-';
    if (*s == '-' || *s == '+')
        s++;
    uint32_t v = 0;
    for (; *s >= '0' && *s <= '9'; s++)
        v = v < 100000 ? v * 10 + (uint32_t)(*s - '0') : v;
    v *= 100;
    if (*s == '.') {
        s++;
        for (unsigned part = 10; *s >= '0' && *s <= '9'; s++, part /= 10)
            v += (uint32_t)(*s - '0') * part;
    }
    bool percent = *s == '%';
    *at = s + percent;
    return (uint32_t)(percent ? CSS_PERCENT : CSS_NUMBER) << 28 | (minus ? 0 : v);
}

static uint32_t css_hex(const char **at)
{
    char digit[9] = "";
    const char *s = *at;
    size_t n = strspn(s, "0123456789abcdefABCDEF");
    *at = s + n;
    if (n != 3 && n != 4 && n != 6 && n != 8)
        return 0;
    for (size_t i = 0; i < 8; i++)
        digit[i] = n < 5 ? (i / 2 < n ? s[i / 2] : 'f') : i < n ? s[i] : 'f';
    uint32_t v = strtoul(digit, NULL, 16);
    return css_colour(v >> 24, v >> 16 & 255, v >> 8 & 255, (int)(v & 255) / 17);
}

static uint32_t css_called(const char *name, size_t n)
{
    static const char colours[] =
        " black #000000 silver #c0c0c0 gray #808080 grey #808080 white #ffffff maroon #800000"
        " red #ff0000 purple #800080 fuchsia #ff00ff magenta #ff00ff green #008000 lime #00ff00"
        " olive #808000 yellow #ffff00 navy #000080 blue #0000ff teal #008080 aqua #00ffff"
        " cyan #00ffff orange #ffa500 aliceblue #f0f8ff antiquewhite #faebd7 azure #f0ffff"
        " beige #f5f5dc blueviolet #8a2be2 brown #a52a2a cadetblue #5f9ea0 chocolate #d2691e"
        " coral #ff7f50 cornflowerblue #6495ed cornsilk #fff8dc crimson #dc143c darkblue #00008b"
        " darkgray #a9a9a9 darkgreen #006400 darkgrey #a9a9a9 darkorange #ff8c00 darkred #8b0000"
        " darkslateblue #483d8b darkslategray #2f4f4f deeppink #ff1493 deepskyblue #00bfff"
        " dimgray #696969 dimgrey #696969 dodgerblue #1e90ff firebrick #b22222"
        " floralwhite #fffaf0 forestgreen #228b22 gainsboro #dcdcdc ghostwhite #f8f8ff"
        " gold #ffd700 goldenrod #daa520 honeydew #f0fff0 hotpink #ff69b4 indianred #cd5c5c"
        " indigo #4b0082 ivory #fffff0 khaki #f0e68c lavender #e6e6fa lemonchiffon #fffacd"
        " lightblue #add8e6 lightcyan #e0ffff lightgray #d3d3d3 lightgreen #90ee90"
        " lightgrey #d3d3d3 lightpink #ffb6c1 lightskyblue #87cefa lightsteelblue #b0c4de"
        " lightyellow #ffffe0 linen #faf0e6 mediumblue #0000cd midnightblue #191970"
        " mintcream #f5fffa moccasin #ffe4b5 oldlace #fdf5e6 olivedrab #6b8e23 orangered #ff4500"
        " pink #ffc0cb plum #dda0dd powderblue #b0e0e6 rebeccapurple #663399 royalblue #4169e1"
        " saddlebrown #8b4513 salmon #fa8072 seagreen #2e8b57 seashell #fff5ee sienna #a0522d"
        " skyblue #87ceeb slateblue #6a5acd slategray #708090 snow #fffafa steelblue #4682b4"
        " tan #d2b48c thistle #d8bfd8 tomato #ff6347 violet #ee82ee wheat #f5deb3"
        " whitesmoke #f5f5f5 yellowgreen #9acd32";
    char key[24];
    if (n + 4 > sizeof key)
        return 0;
    key[0] = ' ';
    for (size_t i = 0; i < n; i++)
        key[i + 1] = (char)lower(name[i]);
    strcpy(key + n + 1, " #");
    const char *s = strstr(colours, key);
    if (!s)
        return 0;
    s += n + 3;
    return css_hex(&s);
}

static uint32_t *css_variable(css_t *c, uint32_t hash)
{
    c->work += (uint32_t)c->vars;
    for (int at = c->words - 2; at >= c->words - 2 * c->vars; at -= 2)
        if (c->pool[at] == hash)
            return &c->pool[at + 1];
    return NULL;
}

/* Three or four parts of rgb() or hsl(). */
static uint32_t css_mixed(const uint32_t part[4], int count, bool hsl)
{
    int v[3], alpha = 15;
    for (int i = 0; i < 3; i++) {
        v[i] = (int)(part[i] & 0xfffffff);
        if (!hsl)
            v[i] =
                css_within(css_kind(part[i]) == CSS_PERCENT ? v[i] * 51 / 2000 : v[i] / 100, 255);
    }
    if (count > 3 && css_kind(part[3]) == CSS_COLOUR)
        count = 3;
    if (count > 3) {
        int a = (int)(part[3] & 0xfffffff);
        alpha = css_within(((css_kind(part[3]) == CSS_PERCENT ? a / 100 : a) * 15 + 50) / 100, 15);
    }
    if (hsl) {
        float hue = (float)(v[0] % 36000) / 3000, s = (float)css_within(v[1], 10000) / 10000;
        float l = (float)css_within(v[2], 10000) / 10000, reach = s * (l < 0.5f ? l : 1 - l);
        static const uint8_t from[] = {0, 8, 4};
        for (int i = 0; i < 3; i++) {
            float k = hue + from[i];
            if (k >= 12)
                k -= 12;
            float up = k - 3 < 9 - k ? k - 3 : 9 - k;
            up = up > 1 ? 1 : up < -1 ? -1 : up;
            v[i] = css_within((int)((l - reach * up) * 255 + 0.5f), 255);
        }
    }
    return css_colour(v[0], v[1], v[2], alpha);
}

/* To the end of a function, past what nests in it. */
static const char *css_close_bracket(const char *s)
{
    for (int open = 1; *s; s++) {
        open += *s == '(' ? 1 : *s == ')' ? -1 : 0;
        if (!open)
            return s + 1;
    }
    return s;
}

/* One value, or 0 for a word without a meaning here. Goes on by a byte or more. */
static uint32_t css_value(css_t *c, const char **at, int depth)
{
    const char *s = css_skip(*at);
    uint32_t v = 0;
    if (!*s) {
        *at = s;
        return 0;
    }
    if (*s == '#') {
        s++;
        v = css_hex(&s);
    } else if ((*s >= '0' && *s <= '9') ||
               (strchr("-+.", *s) && ((s[1] >= '0' && s[1] <= '9') || s[1] == '.'))) {
        v = css_number(&s);
        if (((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z')) && !starts(s, "deg"))
            v = (v & 0xfffffff) | (uint32_t)CSS_LENGTH << 28;
        while ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z'))
            s++;
    } else {
        const char *name = s;
        while (*s && !css_space(*s) && !strchr("(),/;", *s))
            s++;
        size_t n = (size_t)(s - name);
        if (!n)
            s++;
        else if (*s != '(') {
            if (css_has(name, n, "transparent"))
                v = css_colour(0, 0, 0, 0);
            else if (css_has(name, n, "inherit") || css_has(name, n, "currentcolor") ||
                     css_has(name, n, "unset"))
                v = (uint32_t)CSS_INHERIT << 28;
            else
                v = css_called(name, n);
        } else {
            const char *in = css_skip(++s);
            s = css_close_bracket(s);
            bool hsl = starts(name, "hsl");
            if (depth >= CSS_NESTED)
                v = 0;
            else if (starts(name, "var(")) {
                n = strcspn(in, " \t\r\n,)");
                uint32_t hash = css_hash('-', in, n);
                const uint32_t *known = css_variable(c, hash);
                in = css_skip(in + n);
                if (known)
                    v = *known;
                else if (*in == ',') {
                    in++;
                    v = css_value(c, &in, depth + 1);
                }
            } else if (starts(name, "light-dark("))
                v = css_value(c, &in, depth + 1);
            else if (hsl || starts(name, "rgb")) {
                uint32_t part[4];
                int count = 0;
                while (in < s && *in && *in != ')' && count < 4) {
                    if (strchr(" \t\r\n,/", *in)) {
                        in++;
                        continue;
                    }
                    uint32_t one = css_value(c, &in, depth + 1);
                    if (!one && count < 3) {
                        count = 0;
                        break;
                    }
                    if (!one) /* An opacity that is not known is taken as full. */
                        break;
                    /* A variable can hold all three parts at once. */
                    if (css_kind(one) == CSS_COLOUR && !count) {
                        for (int i = 0; i < 3; i++)
                            part[i] =
                                (uint32_t)CSS_NUMBER << 28 | (one >> (16 - 8 * i) & 255) * 100;
                        count = 3;
                        hsl = false;
                    } else
                        part[count++] = one;
                }
                if (count >= 3)
                    v = css_mixed(part, count, hsl);
            }
        }
    }
    *at = s;
    return v;
}

static void css_define(css_t *c, const char *name, const char *s)
{
    uint32_t v = css_value(c, &s, 0);
    if (css_kind(v) == CSS_NUMBER && *css_skip(s)) {
        /* "51 51 51" is the inside of rgb(), and "0 0% 20%" that of hsl(). */
        uint32_t part[4] = {v};
        part[1] = css_value(c, &s, 0);
        part[2] = css_value(c, &s, 0);
        unsigned kind = css_kind(part[1]);
        if ((kind == CSS_NUMBER || kind == CSS_PERCENT) && css_kind(part[2]) == kind)
            v = css_mixed(part, 3, kind == CSS_PERCENT);
    }
    if (!v || css_kind(v) >= CSS_INHERIT) /* No size is ever asked for. */
        return;
    uint32_t hash = css_literal('-', name), *known = css_variable(c, hash);
    if (!known) {
        int spare = c->words - 2 * c->vars - c->used;
        if (2 * c->vars >= c->words / 3 || spare < CSS_TOKENS + CSS_STYLE_WORDS + 2) {
            c->crowded = true;
            return;
        }
        c->vars++;
        known = &c->pool[c->words + 1 - 2 * c->vars];
        known[-1] = hash;
    }
    *known = v;
}

/* --- Declarations --- */

static void css_put(css_t *c, int property, uint32_t bits, bool strong)
{
    css_style_t *s = &c->style;
    unsigned bit = 1u << property;
    if (s->strong & bit && !strong)
        return;
    s->set |= (uint16_t)bit;
    if (strong)
        s->strong |= (uint16_t)bit;
    s->value = (s->value & ~css_bits[property]) | bits;
}

static void css_paint(css_t *c, int property, uint32_t v, bool strong)
{
    bool was = c->style.strong >> property & 1;
    if (was && !strong)
        return;
    css_put(c, property, 0, strong);
    uint16_t colour = rgb(v & 0xffffff);
    unsigned alpha = css_kind(v) == CSS_COLOUR ? v >> 24 & 15 : 0;
    if (property == CSS_INK) {
        c->style.ink = colour;
        c->style.ink_alpha = alpha & 15;
    } else {
        c->style.paper = colour;
        c->style.paper_alpha = alpha & 15;
    }
}

/* 0 when the size says nothing new. */
static uint32_t css_size(const char *s)
{
    s = css_skip(s);
    if (strchr("0123456789.", *s)) {
        uint32_t v = css_number(&s) & 0xfffffff;
        if (s[-1] == '%')
            v /= 100;
        else if (starts(s, "em"))
            ;
        else if (starts(s, "rem"))
            return v < 75 ? CSS_SMALL : v < 113 ? CSS_USUAL : CSS_LARGE;
        else {
            v = starts(s, "pt") ? v * 4 / 3 : starts(s, "px") ? v : 0;
            return !v ? 0 : v < 1180 ? CSS_SMALL : v < 1800 ? CSS_USUAL : CSS_LARGE;
        }
        /* Of the size around it. */
        return v < 88 ? CSS_SMALL : v < 113 ? 0 : CSS_LARGE;
    }
    if (starts(s, "x-sm") || starts(s, "xx-sm") || starts(s, "sm"))
        return CSS_SMALL;
    return starts(s, "medium") ? CSS_USUAL : starts(s, "x-l") || starts(s, "xx-l") ? CSS_LARGE : 0;
}

/* `margin` and `padding`. Here only whether there is space counts, and not how much. */
static void css_room(css_t *c, const char *side, const char *s, bool strong)
{
    uint32_t length[4] = {0};
    int n = 0;
    while (*(s = css_skip(s)) && n < 4) {
        uint32_t v = strchr("0123456789.", *s) ? css_number(&s) & 0xfffffff : 0;
        length[n++] = starts(s, "px")          ? v
                      : starts(s, "pt")        ? v * 4 / 3
                      : *s == 'e' || *s == 'r' ? v * 16
                                               : 0;
        s += strcspn(s, " \t\r\n");
    }
    bool across = !strcmp(side, "-left") || !strcmp(side, "-right");
    bool down = !strcmp(side, "-top") || !strcmp(side, "-bottom");
    if (*side && !across && !down)
        return;
    bool above = length[0] >= 400 || length[2] >= 400;
    bool beside = (*side || n < 2 ? length[0] : length[1]) >= 300;
    /* In one rule either of the two can make the space. */
    if (!across && !(c->style.value & CSS_ROOMY))
        css_put(c, CSS_IS_ROOMY, above ? CSS_ROOMY : 0, strong);
    if (!down && !(c->style.value & CSS_APART))
        css_put(c, CSS_IS_APART, beside ? CSS_APART : 0, strong);
}

static bool css_heavy(const char *s)
{
    for (char word[] = "600"; *word <= '9'; ++*word)
        if (css_says(s, word))
            return true;
    return css_says(s, "bold") || css_says(s, "bolder");
}

/* `border: 0` and the like take a line away. */
static bool css_drawn(const char *s)
{
    for (const char *p = s; *p; p += strcspn(p, " \t\r\n"), p = css_skip(p))
        if (*p == '0' && !(css_number(&p) & 0xfffffff))
            return false;
    return *css_skip(s) && !css_says(s, "none") && !css_says(s, "hidden");
}

static void css_property(css_t *c, const char *name, const char *s, bool strong)
{
    if (!strncmp(name, "background", 10) && (!name[10] || !strcmp(name + 10, "-color"))) {
        /* A picture is not shown, so what was under it stays. */
        uint32_t v = 0;
        for (const char *p = s; *p && css_kind(v) != CSS_COLOUR;)
            v = css_value(c, &p, 0);
        if (v || !name[10])
            css_paint(c, CSS_PAPER, v, strong);
    } else if (!strcmp(name, "color")) {
        uint32_t v = css_value(c, &s, 0);
        if (css_kind(v) == CSS_COLOUR || css_kind(v) == CSS_INHERIT)
            css_paint(c, CSS_INK, v, strong);
    } else if (!strcmp(name, "font-weight")) {
        if (css_heavy(s))
            css_put(c, CSS_IS_BOLD, CSS_BOLD, strong);
        else if (css_says(s, "normal") || css_says(s, "lighter") || (*s >= '1' && *s < '6'))
            css_put(c, CSS_IS_BOLD, 0, strong);
    } else if (!strcmp(name, "font")) {
        if (css_says(s, "inherit"))
            return;
        css_put(c, CSS_IS_BOLD, css_heavy(s) ? CSS_BOLD : 0, strong);
        for (; *s; s += strcspn(s, " \t\r\n"), s = css_skip(s)) {
            uint32_t size = css_size(s);
            if (size)
                css_put(c, CSS_SIZES, size, strong);
        }
    } else if (!strcmp(name, "font-size")) {
        uint32_t size = css_size(s);
        if (size)
            css_put(c, CSS_SIZES, size, strong);
    } else if (!strcmp(name, "text-decoration") || !strcmp(name, "text-decoration-line")) {
        bool under = css_says(s, "underline");
        if (under || css_says(s, "none"))
            css_put(c, CSS_IS_UNDER, under ? CSS_UNDER : 0, strong);
    } else if (!strcmp(name, "text-align")) {
        bool center = css_says(s, "center"), right = css_says(s, "right") || css_says(s, "end");
        css_put(c, CSS_ALIGNS, center ? CSS_CENTER : right ? CSS_RIGHT : 0, strong);
    } else if (!strcmp(name, "display")) {
        uint32_t shown = css_says(s, "none")     ? CSS_NONE
                         : css_says(s, "inline") ? CSS_INLINE
                         : starts(s, "inline-")  ? CSS_IN_BLOCK
                         : css_says(s, "block")  ? CSS_BLOCK
                         : css_says(s, "flex")   ? CSS_FLEX
                                                 : 0;
        css_put(c, CSS_SHOWS, shown, strong);
    } else if (!strcmp(name, "visibility"))
        css_put(c, CSS_IS_GHOST, css_says(s, "hidden") ? CSS_GHOST : 0, strong);
    else if (!strcmp(name, "list-style") || !strcmp(name, "list-style-type"))
        css_put(c, CSS_IS_BARE, css_says(s, "none") ? CSS_BARE : 0, strong);
    else if (!strcmp(name, "white-space"))
        css_put(c, CSS_IS_PRE, starts(s, "pre") ? CSS_PRE : 0, strong);
    else if (!strcmp(name, "border-bottom"))
        css_put(c, CSS_IS_BELOW, css_drawn(s) ? CSS_BELOW : 0, strong);
    else if (!strcmp(name, "border-top"))
        css_put(c, CSS_IS_ABOVE, css_drawn(s) ? CSS_ABOVE : 0, strong);
    else if (!strcmp(name, "border") && !css_drawn(s)) {
        css_put(c, CSS_IS_BELOW, 0, strong);
        css_put(c, CSS_IS_ABOVE, 0, strong);
    } else if (!strcmp(name, "flex-direction") || !strcmp(name, "flex-flow"))
        css_put(c, CSS_IS_COLUMN, strstr(s, "column") ? CSS_COLUMN : 0, strong);
    else if (!strcmp(name, "float"))
        css_put(c, CSS_IS_LEFT, css_says(s, "left") ? CSS_LEFT : 0, strong);
    else if (!strncmp(name, "margin", 6))
        css_room(c, name + 6, s, strong);
    else if (!strncmp(name, "padding", 7))
        css_room(c, name + 7, s, strong);
}

static void css_declare(css_t *c)
{
    c->text[c->length] = 0;
    char *name = css_trim(c->text), *s = strchr(name, ':');
    if (!c->flood && s && s > name) {
        char *end = s;
        while (end > name && css_space(end[-1]))
            end--;
        *end = 0;
        s = css_trim(s + 1);
        char *mark = strchr(s, '!');
        bool strong = mark && strstr(mark, "important");
        if (mark)
            *mark = 0;
        if (name[0] == '-' && name[1] == '-') {
            if (c->root && c->work < CSS_WORK)
                css_define(c, name, s);
        } else if (c->count)
            css_property(c, name, s, strong);
    }
    c->length = 0;
    c->flood = false;
}

/* --- Sheets --- */

/* A rule in the pool: a word with its length and that of the style, then selectors and the style.
 * A selector is a word with the number of names and the weight, and the names. */
enum { CSS_IN_SELECTOR, CSS_IN_RULE, CSS_IN_AT, CSS_IN_SKIPPED };

static void css_selector_start(css_t *c)
{
    c->selector = c->used;
    c->tokens = c->weight = c->join = c->kind = c->nested = 0;
    c->bad = c->begun = false;
}

static void css_rule_start(css_t *c)
{
    c->state = CSS_IN_SELECTOR;
    c->used = c->rule;
    c->count = 0;
    c->root = false;
    c->full = c->words - 2 * c->vars - c->used < CSS_TOKENS + 2 + CSS_STYLE_WORDS;
    c->used += !c->full;
    css_selector_start(c);
}

static void css_token(css_t *c, uint32_t hash, unsigned weight)
{
    uint32_t join = c->begun || !c->tokens ? 0 : c->join == '>' ? CSS_CHILD : CSS_INSIDE;
    c->begun = true;
    c->join = 0;
    int at = c->selector + 1 + c->tokens;
    if (c->full || c->tokens == CSS_TOKENS || at >= c->words - 2 * c->vars - CSS_STYLE_WORDS) {
        c->crowded = c->crowded || c->tokens < CSS_TOKENS;
        c->bad = true;
        return;
    }
    c->pool[at] = hash | join;
    c->tokens++;
    c->weight = (uint8_t)css_within((int)(c->weight + weight), 250);
}

static void css_name_end(css_t *c)
{
    int kind = c->kind;
    uint32_t hash = css_seal(c->hash);
    c->kind = 0;
    /* The signs of an HTML comment around a sheet look like a name of dashes. */
    if (!kind || (kind == 't' && !c->solid))
        return;
    if (!c->letters)
        c->bad = true;
    else if (kind != ':')
        css_token(c, hash, kind == '#' ? 64 : kind == '.' ? 8 : 1);
    else if (hash == css_literal(':', "link") || hash == css_literal(':', "any-link"))
        css_token(c, css_literal(':', "link"), 8);
    else if (hash == css_literal(':', "root"))
        css_token(c, css_literal('t', "html"), 8);
    else
        c->bad = true;
}

static void css_selector_end(css_t *c)
{
    css_name_end(c);
    if (c->tokens && !c->bad) {
        const uint32_t *name = &c->pool[c->selector + 1];
        bool wanted = c->keep;
        if (c->tokens == 1 &&
            (*name == css_literal('t', "html") || *name == css_literal('t', "body")))
            c->root = true;
        for (int i = 0; i < c->tokens; i++) {
            uint32_t hash = name[i] & CSS_NAME;
            wanted = wanted && (hash == CSS_ANY || css_marked(c, hash));
        }
        if (wanted) {
            c->pool[c->selector] = c->tokens | (uint32_t)c->weight << 8;
            c->used = c->selector + 1 + c->tokens;
            c->count++;
        }
    }
    css_selector_start(c);
}

static void css_rule_end(css_t *c)
{
    css_declare(c);
    /* Most rules of a sheet only take a margin away, which there was none of to begin with. */
    const unsigned room = 1u << CSS_IS_ROOMY | 1u << CSS_IS_APART;
    bool counts = c->style.set & ~room || c->style.value & (CSS_ROOMY | CSS_APART);
    if (c->count && counts) {
        uint32_t words = CSS_STYLE_WORDS - !(c->style.set & (1 << CSS_INK | 1 << CSS_PAPER));
        memcpy(&c->pool[c->used], &c->style, words * sizeof(uint32_t));
        c->pool[c->rule] = ((uint32_t)(c->used - c->rule) + words) | words << 16;
        c->rule = c->used + (int)words;
    }
    css_rule_start(c);
}

static void css_statement(css_t *c)
{
    c->text[c->length] = 0;
    if (c->flood || !c->import || !starts(c->text, "@import"))
        return;
    char *s = css_trim(c->text + 7);
    bool call = starts(s, "url(");
    if (call)
        s = css_trim(s + 4);
    char quote = *s == '"' || *s == '\'' ? *s++ : 0;
    size_t n = quote ? strcspn(s, quote == '"' ? "\"" : "'") : strcspn(s, " \t\r\n)");
    char *rest = s + n;
    if (*rest)
        *rest++ = 0;
    if (call && quote && *css_trim(rest) == ')')
        rest = css_trim(rest) + 1;
    if (*s && css_media(rest))
        c->import(c->context, s);
}

static void css_letter(css_t *c, int ch)
{
    if (!c->kind) {
        c->kind = 't';
        c->hash = css_add(2166136261u, 't');
        c->letters = 0;
        c->solid = false;
    }
    c->hash = css_add(c->hash, lower(ch));
    c->solid = c->solid || ch != '-';
    c->letters = 1;
}

static void css_in_selector(css_t *c, int ch)
{
    if (ch == '{') {
        c->nested = 0;
        css_selector_end(c);
        c->state = CSS_IN_RULE;
        c->style = (css_style_t){0};
        c->length = 0;
        c->flood = false;
    } else if (ch == '}' || ch == ';')
        css_rule_start(c);
    else if (ch == '(' || ch == '[') {
        c->bad = true;
        c->nested += c->nested < 200;
    } else if (c->nested)
        c->nested -= ch == ')' || ch == ']';
    else if (ch == ',')
        css_selector_end(c);
    else if (css_space(ch) || ch == '>') {
        css_name_end(c);
        c->begun = false;
        if (ch == '>' || !c->join)
            c->join = ch == '>' ? '>' : ' ';
    } else if (ch == '.' || ch == '#' || ch == ':') {
        css_name_end(c);
        c->kind = (uint8_t)ch;
        c->hash = css_add(2166136261u, ch);
        c->letters = 0;
    } else if (ch == '*')
        css_token(c, CSS_ANY, 0);
    else if (ch == '@' && !c->tokens && !c->kind) {
        c->state = CSS_IN_AT;
        c->text[0] = '@';
        c->length = 1;
        c->flood = false;
    } else if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
               ch == '-' || ch == '_' || ch >= 128)
        css_letter(c, ch);
    else if (ch != '<' && ch != '!')
        c->bad = true;
}

static void css_write(css_t *c, int ch)
{
    if (c->length + 1 < CSS_TEXT)
        c->text[c->length++] = (char)(c->state == CSS_IN_RULE ? lower(ch) : ch);
    else
        c->flood = true;
}

static void css_sign(css_t *c, int ch)
{
    bool text = c->state == CSS_IN_RULE || c->state == CSS_IN_AT;
    if (c->escape || c->quote) {
        if (c->escape)
            c->escape = false;
        else if (ch == '\\')
            c->escape = true;
        else if (ch == c->quote || ch == '\n')
            c->quote = 0;
        if (text)
            css_write(c, ch);
        else if (c->state == CSS_IN_SELECTOR && !c->quote && !c->nested)
            css_letter(c, ch);
        return;
    }
    if (ch == '\\') {
        c->escape = true;
        return;
    }
    if (ch == '"' || ch == '\'') {
        c->quote = (char)ch;
        if (text)
            css_write(c, ch);
        else
            c->bad = true;
        return;
    }
    switch (c->state) {
    case CSS_IN_SELECTOR:
        css_in_selector(c, ch);
        break;
    case CSS_IN_RULE:
        if (c->nested) { /* In brackets, such as those of an address, no sign is special. */
            c->nested += ch == '(' && c->nested < 200;
            c->nested -= ch == ')';
            css_write(c, ch);
        } else if (ch == '}')
            css_rule_end(c);
        else if (ch == ';')
            css_declare(c);
        else if (ch == '{') {
            /* A rule in a rule, which only new sites have. */
            c->length = 0;
            c->nested = 1;
            c->back = CSS_IN_RULE;
            c->state = CSS_IN_SKIPPED;
        } else {
            c->nested = ch == '(';
            css_write(c, ch);
        }
        break;
    case CSS_IN_AT:
        if (ch == ';' || ch == '}') {
            css_statement(c);
            css_rule_start(c);
        } else if (ch == '{') {
            c->text[c->length] = 0;
            bool enter = (starts(c->text, "@media") && !c->flood && css_media(c->text + 6)) ||
                         starts(c->text, "@layer");
            css_rule_start(c);
            if (!enter) {
                c->nested = 1;
                c->back = CSS_IN_SELECTOR;
                c->state = CSS_IN_SKIPPED;
            }
        } else
            css_write(c, ch);
        break;
    default:
        if (ch == '{' && c->nested < 250)
            c->nested++;
        else if (ch == '}' && !--c->nested)
            c->state = c->back;
    }
}

/* Most signs of a sheet only go on with a name or a value, or stand in a rule that the page does
 * not need. Takes those at once and gives their number. */
static int css_run(css_t *c, const char *s, int n)
{
    /* Quotes, brackets, both slashes and both braces. */
    static const uint32_t special[8] = {0, 0x8384, 1u << 28, 5u << 27};
    int k = 0;
    if (c->comment || c->slash || c->quote || c->escape || c->state == CSS_IN_AT)
        return 0;
    if (c->state == CSS_IN_SELECTOR) {
        for (; c->kind && !c->nested && k < n; k++) {
            int ch = lower(s[k]);
            if (!(ch >= 'a' && ch <= 'z') && !(ch >= '0' && ch <= '9') && ch != '-' && ch != '_')
                break;
            css_letter(c, ch);
        }
        return k;
    }
    bool wanted = c->state == CSS_IN_RULE && (c->count || c->root);
    if (wanted && c->nested)
        return 0;
    for (; k < n; k++) {
        unsigned char ch = (unsigned char)s[k];
        if (special[ch / 32] >> ch % 32 & 1 || (wanted && ch == ';'))
            break;
        if (wanted)
            css_write(c, ch);
    }
    return k;
}

static void css_feed(css_t *c, const char *data, int count)
{
    for (int i = 0; i < count; i++) {
        i += css_run(c, data + i, count - i);
        if (i == count)
            break;
        unsigned char ch = (unsigned char)data[i];
        if (c->comment) {
            c->comment = !(c->last == '*' && ch == '/');
            c->last = ch;
            continue;
        }
        if (c->slash) {
            c->slash = false;
            if (ch == '*') {
                c->comment = true;
                c->last = 0;
                continue;
            }
            css_sign(c, '/');
        }
        if (ch == '/' && !c->quote && !c->escape)
            c->slash = true;
        else
            css_sign(c, ch);
    }
}

/* Ready for the next sheet, also after one that broke off. */
static void css_sheet(css_t *c)
{
    c->comment = c->slash = c->escape = c->flood = false;
    c->quote = 0;
    c->length = 0;
    css_rule_start(c);
}

/* A `style` of one tag. */
static css_style_t css_own(css_t *c, const char *s, size_t n)
{
    css_sheet(c);
    c->state = CSS_IN_RULE;
    c->style = (css_style_t){0};
    c->count = 1;
    for (; n && *s != '{' && *s != '}'; n--)
        css_feed(c, s++, 1);
    c->nested = 0;
    css_declare(c);
    css_style_t style = c->style;
    css_sheet(c);
    return style;
}

/* --- Colours that can be read --- */

static void css_parts(uint16_t v, int part[3])
{
    part[0] = (v >> 11) * 255 / 31;
    part[1] = (v >> 5 & 63) * 255 / 63;
    part[2] = (v & 31) * 255 / 31;
}

static uint16_t css_blend(uint16_t under, uint16_t over, int part, int whole)
{
    int a[3], b[3];
    css_parts(under, a);
    css_parts(over, b);
    for (int i = 0; i < 3; i++)
        a[i] += (b[i] - a[i]) * part / whole;
    return gfx_rgb((uint8_t)a[0], (uint8_t)a[1], (uint8_t)a[2]);
}

/* As in WCAG 2, with a polynomial in place of the power. */
static float css_light(uint16_t v)
{
    static const float share[] = {0.2126f, 0.7152f, 0.0722f};
    int part[3];
    float sum = 0.05f;
    css_parts(v, part);
    for (int i = 0; i < 3; i++) {
        float x = (float)part[i] / 255;
        sum += share[i] * x * (x * (x * 0.305306f + 0.682171f) + 0.012523f);
    }
    return sum;
}

static float css_contrast(uint16_t a, uint16_t b)
{
    float x = css_light(a), y = css_light(b);
    return x > y ? x / y : y / x;
}

/* A colour that is a little too pale moves towards black or white and keeps its tone. One that
 * nobody could see stood on a picture we do not show, and gives way to the usual one. */
static uint16_t css_readable(const css_t *c, uint16_t ink, uint16_t paper, bool link)
{
    float contrast = css_contrast(ink, paper);
    if (contrast >= 4.5f)
        return ink;
    /* On a middling grey only real black or white will do. */
    bool dark = css_contrast(0, paper) > css_contrast(c->light, paper);
    uint16_t far = !dark ? c->light : css_contrast(c->dark, paper) < 4.5f ? 0 : c->dark;
    if (contrast < 1.5f)
        ink = link ? c->blue : far;
    for (int i = 0; i < 8; i++) {
        uint16_t moved = css_blend(ink, far, i, 8);
        if (css_contrast(moved, paper) >= 4.5f)
            return moved;
    }
    return far;
}

static uint8_t css_look(css_t *c, const css_box_t *b, bool link)
{
    uint32_t size = b->value & CSS_SIZE;
    bool bold = b->value & CSS_BOLD;
    css_look_t want = {.raw = b->ink, .paper = b->paper};
    want.face = (uint8_t)(size == CSS_SMALL                          ? CSS_NOTE_FACE + bold
                          : b->value & CSS_HEAD && size != CSS_USUAL ? CSS_TITLE_FACE
                                                                     : CSS_TEXT_FACE + bold);
    want.flags = (uint8_t)((b->value & CSS_UNDER ? CSS_LINE : 0) | (link ? CSS_LINK : 0));
    int near = 0;
    for (int i = 1; i < CSS_LOOKS; i++) {
        css_look_t *l = &c->looks[i];
        if (!l->ink && !l->paper) { /* Free: what can be read is never black on black. */
            want.ink = css_readable(c, want.raw, want.paper, link);
            *l = want;
            return (uint8_t)i;
        }
        if (l->paper == want.paper && l->flags == want.flags && l->face == want.face) {
            if (l->raw == want.raw)
                return (uint8_t)i;
            near = i;
        }
    }
    return (uint8_t)near;
}

/* --- Tags --- */

enum {
    CSS_VOID = 1,
    CSS_IN_LINE = 2,
    CSS_IS_HEAD = 4,
    CSS_IS_HEAVY = 8,
    CSS_IS_NOTE = 16,
    /* What the style makes of a tag: a block that goes on in the line, and a word with its own. */
    CSS_FLOWS = 32,
    CSS_STANDS = 64,
    CSS_SHUT = 128, /* A menu that opens under a word. */
};
enum {
    CSS_LIST = 1,
    CSS_ITEM = 2,
    CSS_TABLE = 4,
    CSS_ROW = 8,
    CSS_CELL = 16,
    CSS_PARAGRAPH = 32,
    CSS_TERM = 64,
    CSS_CHOICE = 128,
};
typedef struct {
    char name[11];
    uint8_t group, is;
} css_tag_t;

static css_tag_t css_tag(const char *name)
{
    static const css_tag_t tags[] = {
        {"a", 0, CSS_IN_LINE},
        {"b", 0, CSS_IN_LINE | CSS_IS_HEAVY},
        {"i", 0, CSS_IN_LINE},
        {"p", CSS_PARAGRAPH, 0},
        {"q", 0, CSS_IN_LINE},
        {"s", 0, CSS_IN_LINE},
        {"u", 0, CSS_IN_LINE},
        {"br", 0, CSS_VOID},
        {"dd", CSS_TERM, 0},
        {"dl", CSS_LIST, 0},
        {"dt", CSS_TERM, 0},
        {"em", 0, CSS_IN_LINE},
        {"h1", 0, CSS_IS_HEAD | CSS_IS_HEAVY},
        {"h2", 0, CSS_IS_HEAD | CSS_IS_HEAVY},
        {"h3", 0, CSS_IS_HEAVY},
        {"h4", 0, CSS_IS_HEAVY},
        {"h5", 0, CSS_IS_HEAVY},
        {"h6", 0, CSS_IS_HEAVY},
        {"hr", 0, CSS_VOID},
        {"li", CSS_ITEM, 0},
        {"ol", CSS_LIST, 0},
        {"td", CSS_CELL, 0},
        {"th", CSS_CELL, CSS_IS_HEAVY},
        {"tr", CSS_ROW, 0},
        {"tt", 0, CSS_IN_LINE},
        {"ul", CSS_LIST, 0},
        {"bdi", 0, CSS_IN_LINE},
        {"big", 0, CSS_IN_LINE},
        {"col", 0, CSS_VOID},
        {"del", 0, CSS_IN_LINE},
        {"dfn", 0, CSS_IN_LINE},
        {"img", 0, CSS_VOID | CSS_IN_LINE},
        {"ins", 0, CSS_IN_LINE},
        {"kbd", 0, CSS_IN_LINE},
        {"sub", 0, CSS_IN_LINE | CSS_IS_NOTE},
        {"sup", 0, CSS_IN_LINE | CSS_IS_NOTE},
        {"var", 0, CSS_IN_LINE},
        {"wbr", 0, CSS_VOID | CSS_IN_LINE},
        {"abbr", 0, CSS_IN_LINE},
        {"area", 0, CSS_VOID},
        {"base", 0, CSS_VOID},
        {"cite", 0, CSS_IN_LINE},
        {"code", 0, CSS_IN_LINE},
        {"data", 0, CSS_IN_LINE},
        {"font", 0, CSS_IN_LINE},
        {"link", 0, CSS_VOID},
        {"mark", 0, CSS_IN_LINE},
        {"menu", CSS_LIST, 0},
        {"meta", 0, CSS_VOID},
        {"samp", 0, CSS_IN_LINE},
        {"span", 0, CSS_IN_LINE},
        {"time", 0, CSS_IN_LINE},
        {"embed", 0, CSS_VOID},
        {"input", 0, CSS_VOID | CSS_IN_LINE},
        {"label", 0, CSS_IN_LINE},
        {"small", 0, CSS_IN_LINE | CSS_IS_NOTE},
        {"table", CSS_TABLE, 0},
        {"track", 0, CSS_VOID},
        {"button", 0, CSS_IN_LINE},
        {"option", CSS_CHOICE, 0},
        {"select", CSS_LIST, CSS_IN_LINE},
        {"source", 0, CSS_VOID},
        {"strike", 0, CSS_IN_LINE},
        {"strong", 0, CSS_IN_LINE | CSS_IS_HEAVY},
        {"acronym", 0, CSS_IN_LINE},
        {"textarea", 0, CSS_IN_LINE},
        {"figcaption", 0, CSS_IS_NOTE},
    };
    for (unsigned i = 0; i < sizeof tags / sizeof *tags; i++)
        if (*tags[i].name == *name && !strcmp(tags[i].name, name))
            return tags[i];
    /* Tags that a site made up are words unless it says otherwise. */
    return (css_tag_t){.is = strchr(name, '-') ? CSS_IN_LINE : 0};
}

/* The next attribute of a tag: its name, and the value as it stands in the source. */
static const char *css_attribute(const char *s, char name[12], const char **value, size_t *size)
{
    while (css_space(*s) || *s == '/')
        s++;
    size_t n = 0;
    for (; *s && *s != '=' && !css_space(*s) && *s != '/'; s++)
        if (n < 11)
            name[n++] = (char)lower(*s);
    name[n] = 0;
    *value = s;
    *size = 0;
    const char *sign = css_skip(s);
    if (!n && *sign == '=')
        return sign + 1;
    if (!n)
        return NULL;
    if (*sign != '=')
        return s;
    s = css_skip(sign + 1);
    char quote = *s == '"' || *s == '\'' ? *s++ : 0;
    *value = s;
    while (quote && *s && *s != quote)
        s++;
    while (!quote && *s && !css_space(*s))
        s++;
    *size = (size_t)(s - *value);
    return *s && quote ? s + 1 : s;
}

/* The names of one attribute, one by one. Without a kind it only tells that there is one. */
static uint32_t css_next_name(int kind, const char **s, size_t *n)
{
    while (*n && css_space(**s)) {
        ++*s;
        --*n;
    }
    size_t size = 0;
    while (size < *n && !css_space((*s)[size]))
        size++;
    uint32_t hash = !size ? 0 : kind ? css_hash(kind, *s, size) : 1;
    *s += size;
    *n -= size;
    return hash;
}

/* Note which names a page has. True when the tag says anything about its look. */
static bool css_survey(uint8_t *map, const char *tag, const char *s)
{
    char name[12];
    const char *value;
    size_t n;
    bool found = false;
    css_mark(map, css_literal('t', tag));
    while ((s = css_attribute(s, name, &value, &n))) {
        bool id = !strcmp(name, "id");
        if (id || !strcmp(name, "class")) {
            uint32_t hash;
            while ((hash = css_next_name(id ? '#' : '.', &value, &n)))
                css_mark(map, hash);
        } else if (!strcmp(name, "href") && tag[0] == 'a' && !tag[1])
            css_mark(map, css_literal(':', "link"));
        else if (!strcmp(name, "style") || !strcmp(name, "bgcolor") || !strcmp(name, "hidden") ||
                 (!strcmp(name, "color") && !strcmp(tag, "font")) ||
                 (!strcmp(tag, "body") && (!strcmp(name, "text") || !strcmp(name, "link"))))
            found = true;
    }
    return found;
}

/* --- The tape --- */

enum { CSS_NEW = 255 }; /* A style follows that did not come before. */

static void css_bytes(css_t *c, void *data, size_t n)
{
    for (uint8_t *s = data; n--; s++) {
        if (c->taped == CSS_TAPE) {
            if (!c->broken && !c->turn(c->context))
                c->broken = true;
            c->taped = 0;
        }
        if (c->replay)
            *s = c->broken ? 0 : c->tape[c->taped++];
        else
            c->tape[c->taped++] = *s;
    }
}

/* Both directions keep the same list of known styles, so that none has to be written twice. */
static css_style_t css_recall(css_t *c)
{
    css_style_t s = {0};
    uint8_t number = 0;
    css_bytes(c, &number, 1);
    if (number == CSS_NEW) {
        css_bytes(c, &s, sizeof s);
        if (c->knows < CSS_KNOWN)
            c->known[c->knows++] = s;
    } else if (number && number <= c->knows)
        s = c->known[number - 1];
    return s;
}

static void css_note(css_t *c, css_style_t s)
{
    uint8_t number = 0;
    s.strong = 0;
    while (s.set && number < c->knows && memcmp(&c->known[number], &s, sizeof s))
        number++;
    number = !s.set ? 0 : number < c->knows ? (uint8_t)(number + 1) : CSS_NEW;
    css_bytes(c, &number, 1);
    if (number != CSS_NEW)
        return;
    css_bytes(c, &s, sizeof s);
    if (c->knows < CSS_KNOWN)
        c->known[c->knows++] = s;
}

/* The styles of all tags are on the tape. From its start again, without the rules. */
static void css_rewind(css_t *c)
{
    if (!c->turn(c->context))
        c->broken = true;
    c->taped = CSS_TAPE;
    c->knows = c->rule = c->vars = 0;
    c->replay = true;
}

static uint32_t css_mask(unsigned set)
{
    uint32_t mask = 0;
    for (; set; set &= set - 1)
        mask |= css_bits[__builtin_ctz(set)];
    return mask;
}

static const css_box_t *css_top(const css_t *c)
{
    return &c->box[c->deep - 1];
}

/* Before the first tag of a page. */
static void css_page(css_t *c, unsigned ink, unsigned paper, unsigned link)
{
    memset(c->looks, 0, sizeof c->looks);
    c->dark = rgb(ink);
    c->light = rgb(0xffffff);
    c->blue = c->link = rgb(link);
    c->box[0] = (css_box_t){.ink = c->dark, .paper = rgb(paper), .ground = rgb(paper)};
    c->looks[0] = (css_look_t){.raw = c->dark, .paper = rgb(paper), .ink = c->dark};
    c->deep = 1;
    c->named = c->over = 0;
    c->hidden = c->work = 0;
    c->opened = 0;
    c->leaf = c->mute = c->matters = false;
    c->box[0].look = css_look(c, &c->box[0], false);
    c->keep = true;
    css_sheet(c);
}

static bool css_named(css_t *c, int box, uint32_t hash)
{
    int end = box + 1 < c->deep ? c->box[box + 1].names : c->named;
    c->work += (uint32_t)(end - c->box[box].names);
    for (int i = c->box[box].names; i < end; i++)
        if (c->name[i] == hash)
            return true;
    return hash == CSS_ANY;
}

/* From the right: the last part has to be the tag itself, and each part before it some tag
 * around, the nearest one that fits. */
static bool css_matches(css_t *c, const uint32_t *name, int count)
{
    int box = c->deep - 1, last = count - 1;
    bool strict = true;
    while (box > 0) {
        int i = last;
        bool same = true;
        for (;; i--) {
            same = same && css_named(c, box, name[i] & CSS_NAME);
            if (!i || name[i] & (CSS_CHILD | CSS_INSIDE))
                break;
        }
        if (same) {
            if (!i)
                return true;
            strict = name[i] & CSS_CHILD;
            last = i - 1;
        } else if (strict)
            return false;
        box--;
    }
    return false;
}

static void css_apply(css_style_t *got, uint16_t rank[CSS_PROPERTIES], const css_style_t *s,
                      unsigned weight)
{
    for (unsigned set = s->set; set; set &= set - 1) {
        int i = __builtin_ctz(set);
        unsigned r = weight + (s->strong >> i & 1 ? 512 : 0);
        if (r < rank[i])
            continue;
        rank[i] = (uint16_t)r;
        got->set |= (uint16_t)(1 << i);
        got->value = (got->value & ~css_bits[i]) | (s->value & css_bits[i]);
        if (i == CSS_INK) {
            got->ink = s->ink;
            got->ink_alpha = s->ink_alpha;
        } else if (i == CSS_PAPER) {
            got->paper = s->paper;
            got->paper_alpha = s->paper_alpha;
        }
    }
}

/* Tags that may end without saying so: `<li>` ends the one before it. */
enum { CSS_LOOSE = CSS_ITEM | CSS_TERM | CSS_CHOICE | CSS_CELL | CSS_ROW };

/* Past which boxes a tag has no reach. */
static unsigned css_walls(unsigned group)
{
    return group == CSS_TABLE                           ? 0
           : group == CSS_ROW                           ? CSS_TABLE
           : group == CSS_CELL                          ? CSS_TABLE | CSS_ROW
           : group & (CSS_ITEM | CSS_TERM | CSS_CHOICE) ? CSS_TABLE | CSS_LIST
                                                        : CSS_TABLE | CSS_CELL;
}

static void css_ends(css_t *c, css_tag_t tag)
{
    unsigned end = tag.group & CSS_LOOSE;
    unsigned walls = end ? css_walls(end) : CSS_TABLE | CSS_LOOSE | CSS_LIST;
    if (!end && tag.is & (CSS_IN_LINE | CSS_VOID))
        return;
    /* Any block ends a paragraph too. */
    for (int i = c->deep - 1; i > 0; i--) {
        unsigned group = c->box[i].group;
        if (group & (end | CSS_PARAGRAPH)) {
            c->deep = i;
            c->named = c->box[i].names;
            if (group == end)
                return;
        } else if (group & walls)
            return;
    }
}

static uint32_t css_plain_colour(css_t *c, const char *s, size_t n)
{
    char text[32];
    if (n >= sizeof text)
        return 0;
    memcpy(text, s, n);
    text[n] = 0;
    const char *at = text;
    /* Old pages leave the # out. */
    if (n == 6 && strspn(text, "0123456789abcdefABCDEF") == 6)
        return css_hex(&at);
    return css_value(c, &at, 0);
}

/* What the attributes in `c->style`, the rules and its own style say about the tag on top. */
static css_style_t css_match(css_t *c, const char *own, size_t own_size)
{
    css_style_t got = {0};
    uint16_t rank[CSS_PROPERTIES] = {0};
    css_apply(&got, rank, &c->style, 0);
    if (c->work > CSS_WORK) {
        c->rule = 0;
        c->crowded = true;
    }
    /* A bit for each name of the tag, and one for CSS_ANY. Most selectors end in a name that it
     * does not have, and need no closer look. */
    uint32_t mine = 1u << CSS_ANY;
    for (int i = css_top(c)->names; i < c->named; i++)
        mine |= 1u << c->name[i] % 32;
    c->work += (uint32_t)c->rule / 4;
    const uint32_t *pool = c->pool;
    for (int at = 0, next, rules = c->rule; at < rules; at = next) {
        next = at + (int)(pool[at] & 0xffff);
        int best = -1, words = (int)(pool[at] >> 16), end = next - words;
        for (int i = at + 1, count; i < end; i += 1 + count) {
            count = (int)(pool[i] & 255);
            if (!(mine >> pool[i + count] % 32 & 1))
                continue;
            int weight = (int)(pool[i] >> 8);
            if (weight > best && css_matches(c, &pool[i + 1], count))
                best = weight;
        }
        if (best < 0)
            continue;
        css_style_t style = {0};
        memcpy(&style, &pool[end], (size_t)words * sizeof(uint32_t));
        css_apply(&got, rank, &style, (unsigned)best);
    }
    if (own) {
        css_style_t style = css_own(c, own, own_size);
        css_apply(&got, rank, &style, 256);
    }
    return got;
}

/* Small rather than fast: this runs for a tag. All that one tag and its words need has to fit into
 * the 16 KB of the instruction cache, or the next tag waits for the flash again. */
#pragma GCC push_options
#pragma GCC optimize("Os")

static void css_open(css_t *c, const char *name, const char *s)
{
    css_tag_t tag = css_tag(name);
    for (int i = 0; i < 2; i++) {
        if (c->opened >> i & 1)
            continue;
        if (i && css_says("html head title meta link base style script noscript", name))
            break;
        c->opened |= (uint8_t)(1 << i);
        const char *left_out = i ? "body" : "html";
        if (strcmp(name, left_out))
            css_open(c, left_out, "");
    }
    css_ends(c, tag);
    if (c->deep == CSS_DEEP || c->named == CSS_NAMES) {
        c->tagged = (css_box_t){.value = css_top(c)->value & (CSS_GONE | CSS_GHOST)};
        c->over += !(tag.is & CSS_VOID) && !(tag.group & (CSS_LOOSE | CSS_PARAGRAPH));
        return;
    }
    const css_box_t *in = css_top(c);
    css_box_t *b = &c->box[c->deep++];
    *b = *in;
    b->value &= CSS_PASSED_ON;
    b->names = (uint8_t)c->named;
    b->group = tag.group;
    b->is = tag.is;
    c->name[c->named++] = css_literal('t', name);
    bool link = false, whole = !strcmp(name, "html") || !strcmp(name, "body");
    if (tag.is & CSS_IS_HEAVY)
        b->value |= CSS_BOLD;
    if (tag.is & CSS_IS_NOTE)
        b->value = (b->value & ~(uint32_t)CSS_SIZE) | CSS_SMALL;
    if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6')
        b->value =
            (b->value & ~(uint32_t)(CSS_SIZE | CSS_HEAD)) | (tag.is & CSS_IS_HEAD ? CSS_HEAD : 0);
    if (!strcmp(name, "u") || !strcmp(name, "ins"))
        b->value |= CSS_UNDER;
    else if (!strcmp(name, "pre"))
        b->value |= CSS_PRE;
    if (tag.group == CSS_LIST)
        b->value &= ~(uint32_t)CSS_BARE;
    /* `center` moves a table and not the text in it. */
    if (tag.group == CSS_TABLE)
        b->value &= ~(uint32_t)CSS_ALIGN;
    if (!strcmp(name, "center"))
        b->value = (b->value & ~(uint32_t)CSS_ALIGN) | CSS_CENTER;

    char word[12];
    const char *value, *own = NULL;
    size_t n, own_size = 0;
    bool shut = !strcmp(name, "details"), chosen = tag.group != CSS_CHOICE;
    css_style_t got;
    c->style = (css_style_t){0};
    while ((s = css_attribute(s, word, &value, &n))) {
        bool id = !strcmp(word, "id");
        if (id || !strcmp(word, "class")) {
            uint32_t hash;
            int kind = c->replay ? 0 : id ? '#' : '.';
            while (c->named < CSS_NAMES && (hash = css_next_name(kind, &value, &n)))
                c->name[c->named++] = hash;
        } else if (!strcmp(word, "style")) {
            own = value;
            own_size = n;
        } else if (!strcmp(word, "open"))
            shut = false;
        else if (!strcmp(word, "selected"))
            chosen = true;
        else if (!strcmp(word, "hidden"))
            css_put(c, CSS_SHOWS, CSS_NONE, false);
        else if (!strcmp(word, "href") && name[0] == 'a' && !name[1])
            link = true;
        else if (!strcmp(word, "align") && tag.group != CSS_TABLE && !(tag.is & CSS_VOID))
            css_put(c, CSS_ALIGNS,
                    css_has(value, n, "center") || css_has(value, n, "middle") ? CSS_CENTER
                    : css_has(value, n, "right")                               ? CSS_RIGHT
                                                                               : 0,
                    false);
        else {
            bool paper = !strcmp(word, "bgcolor"), links = whole && !strcmp(word, "link");
            if (!paper && !links && !(whole && !strcmp(word, "text")) &&
                !(!strcmp(name, "font") && !strcmp(word, "color")))
                continue;
            uint32_t v = css_plain_colour(c, value, n);
            if (css_kind(v) != CSS_COLOUR)
                continue;
            if (links)
                c->link = rgb(v & 0xffffff);
            else
                css_paint(c, paper ? CSS_PAPER : CSS_INK, v, false);
        }
    }
    if (link) {
        b->ink = c->link;
        b->value |= CSS_UNDER;
        if (c->named < CSS_NAMES)
            c->name[c->named++] = css_literal(':', "link");
    }

    if (c->replay)
        got = css_recall(c);
    else {
        got = css_match(c, own, own_size);
        css_note(c, got);
    }
    got.value = (got.value & css_mask(got.set)) | (b->value & ~css_mask(got.set));

    unsigned plain = whole ? 1u << CSS_SHOWS | 1u << CSS_IS_GHOST | 1u << CSS_SIZES : 0;
    c->matters = c->matters || got.set & ~plain;
    b->value = got.value;
    /* Sites draw it with a border, a background or a height, which comes to the same. */
    if (!strcmp(name, "hr"))
        b->value |= CSS_ABOVE;
    if (got.set & 1 << CSS_PAPER && got.paper_alpha)
        b->paper = css_blend(b->paper, got.paper, got.paper_alpha, 15);
    if (got.set & 1 << CSS_INK)
        b->ink = got.ink_alpha ? css_blend(b->paper, got.ink, got.ink_alpha, 15) : in->ink;
    uint32_t shown = b->value & CSS_SHOWN;
    /* `details` in a line is a button with a menu. As a block it is a part of the text, and stays
     * open because nothing here could open it. */
    if (shut && (shown == CSS_INLINE || shown == CSS_IN_BLOCK))
        b->is |= CSS_SHUT;
    if (tag.is & CSS_IN_LINE) {
        /* In a menu whose items stand side by side, each link is often a block. */
        if ((shown == CSS_BLOCK || shown == CSS_FLEX) && !(tag.is & CSS_VOID) &&
            !(in->is & CSS_FLOWS))
            b->is |= CSS_STANDS;
        if (b->value & CSS_BELOW)
            b->value |= CSS_UNDER;
    } else {
        b->ground = b->paper;
        bool small =
            tag.group & (CSS_LIST | CSS_ITEM | CSS_TERM | CSS_PARAGRAPH) || tag.is & CSS_IS_HEAVY;
        bool row = (in->value & (CSS_SHOWN | CSS_COLUMN)) == CSS_FLEX;
        if (!(tag.group & (CSS_TABLE | CSS_ROW | CSS_CELL | CSS_CHOICE)) &&
            (shown == CSS_INLINE || (shown == CSS_IN_BLOCK && small) ||
             (tag.group == CSS_ITEM && shown != CSS_NONE && (row || b->value & CSS_LEFT))))
            b->is |= CSS_FLOWS;
    }
    /* A page that hides itself whole waits for a script to show it. */
    if (whole) {
        b->value &= ~(uint32_t)(CSS_GHOST | CSS_SIZE | CSS_SHOWN);
        shown = 0;
        c->looks[0].paper = b->paper;
        c->looks[0].raw = b->ink;
        c->looks[0].ink = css_readable(c, b->ink, b->paper, false);
        /* For the words that the browser itself puts at the end. */
        c->box[0].paper = c->box[0].ground = b->paper;
        c->box[0].ink = b->ink;
    }
    if (c->show)
        b->value &= ~(uint32_t)CSS_GHOST;
    else if (shown == CSS_NONE || !chosen || (in->is & CSS_SHUT && strcmp(name, "summary")))
        b->value |= CSS_GONE;
    if (!(b->value & CSS_GONE) &&
        (b->ink != in->ink || b->paper != in->paper || link || c->deep == 2 ||
         (b->value ^ in->value) & (CSS_BOLD | CSS_UNDER | CSS_SIZE | CSS_HEAD)))
        b->look = css_look(c, b, link || (in->look && c->looks[in->look].flags & CSS_LINK));
    c->leaf = tag.is & CSS_VOID;
    c->tagged = *b;
    c->mute = b->value & (CSS_GONE | CSS_GHOST);
}

#pragma GCC pop_options

/* `tagged` is what closed, or empty when no such tag is open. */
static void css_close(css_t *c, const char *name)
{
    css_tag_t tag = css_tag(name);
    uint32_t hash = css_literal('t', name);
    c->tagged = (css_box_t){0};
    if (c->over) {
        c->over -= !(tag.is & CSS_VOID) && !(tag.group & (CSS_LOOSE | CSS_PARAGRAPH));
        return;
    }
    for (int i = c->deep - 1; i > 0; i--) {
        const css_box_t *b = &c->box[i];
        if (c->name[b->names] == hash) {
            c->tagged = *b;
            c->deep = i;
            c->named = b->names;
            c->mute = (b->value | css_top(c)->value) & (CSS_GONE | CSS_GHOST);
            return;
        }
        if (b->group & css_walls(tag.group))
            return;
    }
}

/* When all that a tag does is done. */
static void css_settle(css_t *c)
{
    if (c->leaf) {
        c->leaf = false;
        c->named = c->box[--c->deep].names;
    }
    c->mute = css_top(c)->value & (CSS_GONE | CSS_GHOST);
}
