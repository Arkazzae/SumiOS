/* The tag of a picture: which of its addresses to take, and its place among the rows. */
#pragma once
#include "page.h"

/* --- Attributes --- */

enum { MISSING, EMPTY_VALUE, GIVEN, LONG_VALUE };
#define BLANK " \t\r\n"

static bool white(char c)
{
    return (unsigned char)c <= ' ' && (c == ' ' || c == '\n' || c == '\t' || c == '\r');
}

static size_t first_blank(const char *s)
{
    size_t n = 0;
    while (s[n] && !white(s[n]))
        n++;
    return n;
}

/* One that is too long gives what fits. */
static int attr(const char *s, const char *name, char *out, size_t cap)
{
    *out = 0;
    size_t size = strlen(name);
    while (*s) {
        while (white(*s) || *s == '/')
            s++;
        const char *from = s;
        while (*s && *s != '=' && *s != '/' && !white(*s))
            s++;
        bool match = (size_t)(s - from) == size && starts(from, name);
        while (white(*s))
            s++;
        if (*s != '=') {
            if (match)
                return EMPTY_VALUE;
            continue;
        }
        s++;
        while (white(*s))
            s++;
        char quote = (*s == '\'' || *s == '"') ? *s++ : 0;
        size_t written = 0;
        bool word = false;
        if (!match && quote) {
            const char *end = strchr(s, quote);
            s = end ? end : s + strlen(s);
        }
        while (*s && (quote ? *s != quote : (unsigned char)*s > 32)) {
            if (!match) {
                s++;
                continue;
            }
            if (*s != '&' && written + 1 < cap) {
                word = word || (unsigned char)*s > ' ';
                out[written++] = *s++;
                continue;
            }
            char bytes[4] = {*s};
            int k = 1, used = 1;
            size_t end = *s == '&' ? strcspn(s, "; \"'") : 0;
            if (end > 1 && end < 12 && s[end] == ';') {
                char text[12];
                memcpy(text, s + 1, end - 1);
                text[end - 1] = 0;
                unsigned c = entity(text);
                if (c) {
                    k = encode_utf8(bytes, c);
                    used = (int)end + 1;
                }
            }
            if (written + k >= cap) {
                /* Not half a character. */
                if (((unsigned char)*s & 0xc0) == 0x80) {
                    while (written && ((unsigned char)out[written - 1] & 0xc0) == 0x80)
                        written--;
                    written -= written > 0;
                }
                out[written] = 0;
                return LONG_VALUE;
            }
            for (int i = 0; i < k; i++)
                out[written++] = bytes[i];
            word = word || (unsigned char)*bytes > ' ';
            s += used;
        }
        if (match) {
            out[written] = 0;
            return quote && *s != quote ? MISSING : word ? GIVEN : EMPTY_VALUE;
        }
        if (*s)
            s++;
    }
    return MISSING;
}

static bool is(const char *s, const char *word)
{
    return starts(s, word) && !s[strlen(word)];
}

static bool says(const char *at, const char *name, const char *word)
{
    char value[24];
    return attr(at, name, value, sizeof value) == GIVEN && is(value, word);
}

/* Pixels. 0 for a share of the width and for anything else. */
static int pixels(const char *at, const char *name)
{
    char value[12], *end;
    if (attr(at, name, value, sizeof value) != GIVEN)
        return 0;
    unsigned long n = strtoul(value, &end, 10);
    return *end == '%' || n > 9999 ? 0 : (int)n;
}

/* --- Choosing a picture --- */

enum { UNKNOWN_WIDTH = 10000, UNREADABLE = 30000 };

static bool ends(const char *url, size_t n, const char *ending)
{
    size_t k = strlen(ending);
    if (n < k)
        return false;
    for (size_t i = 0; i < k; i++)
        if (lower(url[n - k + i]) != ending[i])
            return false;
    return true;
}

static size_t path_end(const char *url)
{
    size_t n = 0;
    while (url[n] && url[n] != '?' && url[n] != '#' && !white(url[n]))
        n++;
    return n;
}

static bool names_photo(const char *url, size_t n)
{
    return ends(url, n, ".jpg") || ends(url, n, ".jpeg") || ends(url, n, ".png");
}

static bool names_other(const char *url, size_t n)
{
    static const char *const endings[] = {".webp", ".avif", ".gif", ".svg", ".svgz",
                                          ".bmp",  ".ico",  ".jxl", ".heic"};
    for (unsigned i = 0; i < sizeof endings / sizeof *endings; i++)
        if (ends(url, n, endings[i]))
            return true;
    return false;
}

/* By its address, which goes up to a blank. One that does not tell gets a chance. */
static bool readable(const char *url)
{
    size_t n = path_end(url), all = n + first_blank(url + n);
    /* Made from a photo that is there as well. */
    if (ends(url, n, ".webp") && names_photo(url, n - 5))
        return true;
    if (names_other(url, n))
        return false;
    for (size_t i = n; i + 5 <= all; i++)
        if ((starts(url + i, "=webp") || starts(url + i, "=avif")) && !ends(url, i, "auto"))
            return false;
    return true;
}

/* A size like 300x200 in an address, as most servers of pictures write it. */
static bool size_in(const char *url, int *w, int *h)
{
    for (const char *s = url; *s && !white(*s);) {
        int side[2] = {0}, digits[2] = {0};
        const char *q = s;
        for (int i = 0; i < 2; i++) {
            for (; *q >= '0' && *q <= '9' && digits[i] < 5; q++, digits[i]++)
                side[i] = side[i] * 10 + *q - '0';
            if (!i && lower(*q) == 'x')
                q++;
            else if (!i)
                break;
        }
        bool word = s > url && ((s[-1] >= '0' && s[-1] <= '9') ||
                                (lower(s[-1]) >= 'a' && lower(s[-1]) <= 'z'));
        bool more = (lower(*q) >= 'a' && lower(*q) <= 'z') || (*q >= '0' && *q <= '9');
        if (!word && !more && digits[0] > 1 && digits[1] > 1 && digits[0] < 5 && digits[1] < 5) {
            *w = side[0];
            *h = side[1];
            return true;
        }
        s += digits[0] ? digits[0] : 1;
    }
    return false;
}

/* What an address costs, "a.jpg 330w" in a list: the smallest picture that is wide enough is the
 * cheapest, one of an unknown width comes next, and then the widest of the narrow ones. */
static int cost(const char *s)
{
    if (!readable(s))
        return UNREADABLE;
    int w = 0, h = 0;
    const char *more = s + first_blank(s);
    char *end;
    unsigned long n = strtoul(more, &end, 10);
    if (*end == 'x' || *end == '.')
        return UNKNOWN_WIDTH + (n < 9 ? (int)n : 9);
    if (*end == 'w' && n && n < 9999)
        w = (int)n;
    else
        size_in(s, &w, &h);
    return !w ? UNKNOWN_WIDTH : w >= ENOUGH ? w : 2 * UNKNOWN_WIDTH - w;
}

/* Keeps an address when it is better than the one before. False when it holds no picture. */
static bool consider(html_t *p, const char *s)
{
    s += strspn(s, BLANK);
    size_t n = first_blank(s);
    if (!n || n >= sizeof p->found || starts(s, "data:"))
        return false;
    for (size_t i = 0; i < n; i++)
        if (starts(s + i, "placeholder"))
            return false;
    int c = cost(s);
    if (c == UNREADABLE) {
        p->unreadable = true;
        return false;
    }
    if (p->best && p->best <= c)
        return true;
    p->best = c;
    memcpy(p->found, s, n);
    p->found[n] = 0;
    size_t end = path_end(p->found);
    if (ends(p->found, end, ".webp"))
        memmove(p->found + end - 5, p->found + end, n - end + 1);
    return true;
}

static bool consider_attr(html_t *p, const char *at, const char *name)
{
    char value[ADDRESS + 12];
    return attr(at, name, value, sizeof value) == GIVEN && consider(p, value);
}

static void source_tag(html_t *p, const char *at)
{
    char type[16];
    if (!p->sources)
        return;
    int given = attr(at, "type", type, sizeof type);
    if (given == LONG_VALUE || (given == GIVEN && !is(type, "image/jpeg") &&
                                !is(type, "image/png") && !is(type, "image/jpg")))
        p->unreadable = true;
    else if (!consider_attr(p, at, "srcset"))
        consider_attr(p, at, "data-srcset");
}

/* Gives a picture its rows. With a known size the description may stand beside it. */
static void open_picture(html_t *p, uint16_t address_at, uint16_t link, int w, int h)
{
    web_page_t *page = p->page;
    bool known = w && h;
    if (known)
        picture_fit(&w, &h, LINE_W, SHOWN_H);
    else
        w = LINE_W, h = SHOWN_H;
    int rows = (h + 2 * SHOWN_PAD + LINE_H - 1) / LINE_H;
    const char *url = p->links + address_at - 1;
    /* Rather a slightly smaller picture than a row that it hardly touches. */
    if (rows > 1 && h + 2 * SHOWN_PAD - (rows - 1) * LINE_H < LINE_H / 2) {
        int lower_h = --rows * LINE_H - 2 * SHOWN_PAD;
        w = (w * lower_h + h / 2) / h;
        h = lower_h;
    }
    if (p->css)
        p->held = *css_top(p->css);
    p->table[page->pictures++] = (web_picture_t){.name = hash(url, strlen(url), HASH_START),
                                                 .address = address_at,
                                                 .row = (uint16_t)page->count,
                                                 .paper = p->css ? around(p)->paper : rgb(PAPER),
                                                 .w = (uint8_t)(w ? w : 1),
                                                 .h = (uint8_t)h,
                                                 .rows = (unsigned)rows & 15};
    p->open = page->pictures;
    p->open_link = link;
    p->part = 0;
    p->left = known && LINE_W - w - BESIDE_GAP >= BESIDE ? (uint8_t)(w + BESIDE_GAP) : 0;
    p->framing = true;
    p->as.start = true;
    while (p->open && !p->left)
        picture_row(p);
}

static void picture_tag(html_t *p, const char *at)
{
    char alt[DESCRIBED], url[ADDRESS];
    int w = pixels(at, "width"), h = pixels(at, "height");
    int described = attr(at, "alt", alt, sizeof alt);
    for (char *s = alt; *s; s++)
        if ((unsigned char)*s < ' ')
            *s = ' ';
    if (described == LONG_VALUE) {
        /* As far as the last whole word. */
        char *cut = strrchr(alt, ' ');
        if (cut && cut - alt > DESCRIBED / 2)
            *cut = 0;
        copy_text(alt, sizeof alt - 3, alt);
        strcat(alt, "…");
    }
    size_t n = strlen(alt);
    if (names_photo(alt, n) || names_other(alt, n))
        *alt = 0; /* The name of a file says nothing. */
    bool tiny = (w && w < SMALLEST) || (h && h < SMALLEST);
    consider_attr(p, at, "src");
    consider_attr(p, at, "srcset");
    if (!p->best) {
        static const char *const lazy[] = {"data-srcset",   "data-src",      "data-lazy-srcset",
                                           "data-lazy-src", "data-original", "data-lazy"};
        for (unsigned i = 0; i < sizeof lazy / sizeof *lazy; i++)
            consider_attr(p, at, lazy[i]);
    }
    bool fine = p->best && address(url, p->base, p->found), other = p->unreadable;
    if (fine && !(w && h) && !size_in(p->found, &w, &h))
        w = h = 0;
    p->best = 0;
    p->unreadable = p->sources = false;
    /* An empty description marks an image that only decorates. */
    if ((!fine && !other) || described == EMPTY_VALUE || tiny || (w && w < SMALLEST) ||
        (h && h < SMALLEST) || says(at, "aria-hidden", "true") ||
        says(at, "role", "presentation") || says(at, "role", "none"))
        return;
    /* What a page repeats for browsers without scripts. */
    if (p->noscript && !p->line.text[0] && !p->letters) {
        if (p->framing || p->last == p->page->count + 1)
            return;
        if (p->hold && !fine)
            return;
        p->hold = NOTHING;
    }
    /* The same once more, for screens of another shape. */
    if (*alt && !strcmp(alt, p->alt) && (p->framing || p->last == p->page->count + 1))
        return;
    settle(p);
    uint16_t link = p->as.link;
    if (fine && !p->nav && p->page->pictures < (p->found_body ? PICTURES : PICTURES / 2) &&
        p->page->count + SHOWN_ROWS < MAX_ROWS) {
        uint16_t own = keep_address(p, url, ADDRESS_SPACE);
        if (own) {
            break_line(p);
            /* A page about the picture is no better than the picture. */
            const char *to = link ? p->links + link - 1 : "";
            size_t path = path_end(to);
            if (!link || names_photo(to, path) || names_other(to, path))
                link = own;
            open_picture(p, own, link, w, h);
            if (*alt)
                wait_with(p, UNDER_PICTURE, alt);
            return;
        }
    }
    if (link) {
        word_end(p);
        wait_with(p, AS_WORDS, *alt ? alt : T(PICTURE));
        p->weak = !*alt;
    } else if (!fine) {
        break_line(p);
        if (*alt)
            wait_with(p, AS_NOTE, alt);
    } else {
        manner_t was = p->as;
        break_line(p);
        p->as = (manner_t){.style = IMAGE_TEXT, .start = was.start, .bullet = true};
        set_link(p, url);
        phrase(p, *alt ? alt : T(PICTURE));
        break_line(p);
        p->as = was;
        p->as.start = false;
    }
}
