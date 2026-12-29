/* Who answers, and how to read it. */
#pragma once
#include "search.h"

static size_t percent(char *dst, uint8_t b)
{
    static const char digits[] = "0123456789ABCDEF";
    dst[0] = '%';
    dst[1] = digits[b >> 4];
    dst[2] = digits[b & 15];
    dst[3] = 0;
    return 3;
}
/* What needs no escape in any part of an address. */
static bool safe(uint32_t c)
{
    return (c >= '0' && c <= '9') || (lower((int)c) >= 'a' && lower((int)c) <= 'z') || c == '-' ||
           c == '.' || c == '_' || c == '~';
}
static bool add_question(char *url, size_t room, const char *question)
{
    size_t n = strlen(url);
    for (; *question; question++) {
        if (n + 4 > room)
            return false;
        if (safe((uint8_t)*question)) {
            url[n++] = *question;
            url[n] = 0;
        } else
            n += percent(url + n, (uint8_t)*question);
    }
    return true;
}
static void add_address(char url[ADDRESS], bool *cut, const char *s)
{
    size_t n = strlen(url), k = strlen(s);
    if (*cut || n + k >= ADDRESS)
        *cut = true; /* Nothing shorter follows either. */
    else
        memcpy(url + n, s, k + 1);
}

/* The part of an address with the host, NULL when the address is not one of the web. */
static const char *authority(const char *url)
{
    static const char scheme[] = "https";
    size_t n = 0;
    while (n < 5 && lower(url[n]) == scheme[n])
        n++;
    return n >= 4 && !strncmp(url + n, "://", 3) ? url + n + 3 : NULL;
}
static size_t authority_size(const char *p)
{
    return strcspn(p, "/?#");
}
typedef enum { NO_LETTER, SIGN, LATIN, CYRILLIC } letter_t;
/* Characters of a host that stand on the screen as they are. Those that a browser turns into others
 * are none, such as the long s, and neither is anything that only looks like a letter. */
static letter_t letter_of(uint32_t c)
{
    if ((c >= '0' && c <= '9') || c == '-' || c == '.')
        return SIGN;
    if (c < 0x80)
        return lower((int)c) >= 'a' && lower((int)c) <= 'z' ? LATIN : NO_LETTER;
    if (!known(c) || c == 0x130 || c == 0x132 || c == 0x133 || c == 0x13f || c == 0x140 ||
        c == 0x149 || c == 0x17f)
        return NO_LETTER;
    if ((c >= 0xc0 && c < 0x180 && bare(c)) || (c >= 0x218 && c < 0x21c))
        return LATIN;
    return (c >= 0x400 && c < 0x460) || c == 0x490 || c == 0x491 ? CYRILLIC : NO_LETTER;
}
/* Whether a host can be shown so that nobody takes it for another one. */
static bool honest(const char *host, const char *end)
{
    bool latin = false, cyrillic = false, any_cyrillic = false;
    if (host == end || *host == '.')
        return false;
    for (const char *p = host; p < end;) {
        if (*p == '.') {
            if (p[1] == '.')
                return false;
            latin = cyrillic = false;
        }
        letter_t l = letter_of(gfx_utf8(&p, end));
        latin |= l == LATIN;
        cyrillic |= l == CYRILLIC;
        any_cyrillic |= l == CYRILLIC;
        if (l == NO_LETTER || (latin && cyrillic))
            return false;
    }
    /* A whole word of Cyrillic can look Latin, so it needs such an ending too. */
    return !any_cyrillic || cyrillic;
}
/* The host that the address leads to, without `www.` and the port, in lower case. A longer one loses
 * its beginning, as its end says whose it is. False when the host cannot be shown as it is. */
static bool domain_of(char *out, size_t room, const char *url)
{
    static const char dots[] = "\u2026";
    const char *host = authority(url);
    out[0] = 0;
    if (!host)
        return false;
    const char *stop = host + authority_size(host), *end = host;
    while (end < stop && *end != ':')
        end++;
    if (end < stop && (stop - end > 6 || (int)strspn(end + 1, "0123456789") != stop - end - 1))
        return false;
    end -= end > host && end[-1] == '.';
    if (!honest(host, end))
        return false;
    if (end - host > 4 && lower(host[0]) == 'w' && lower(host[1]) == 'w' && lower(host[2]) == 'w' &&
        host[3] == '.' && memchr(host + 4, '.', (size_t)(end - host - 4)))
        host += 4;
    size_t n = 0;
    if ((size_t)(end - host) >= room) {
        host = end - (room - sizeof dots);
        while (((unsigned char)*host & 0xc0) == 0x80)
            host++;
        memcpy(out, dots, n = sizeof dots - 1);
    }
    while (host < end)
        out[n++] = (char)lower(*host++);
    out[n] = 0;
    return true;
}
/* The address was cut before it said where it leads. */
static bool headless(const hit_t *h)
{
    const char *p = authority(h->url);
    return h->cut && (!p || !p[authority_size(p)]);
}

/* ---- Mwmbl: a list of results, whose texts come in parts of ordinary and bold letters ---- */

/* Mwmbl also keeps what a site shows to a program that it does not let in. Only the whole title
 * counts, so an article about such an error stays. */
static bool turned_away(const char *title)
{
    static const char *const titles[] = {
        "attention required! | cloudflare", "just a moment...", "just a moment\u2026", "access denied",
        "access to this page has been denied", "403 forbidden",
    };
    for (size_t i = 0; i < sizeof titles / sizeof *titles; i++) {
        size_t n = 0;
        while (title[n] && lower((unsigned char)title[n]) == (unsigned char)titles[i][n])
            n++;
        if (!titles[i][n] && (!title[n] || !strcmp(title + n, ".")))
            return true;
    }
    return false;
}

static bool mwmbl_url(char *out, size_t room, const char *question)
{
    snprintf(out, room, "https://api.mwmbl.org/api/v1/search/?s=");
    return add_question(out, room, question);
}
static void mwmbl_event(void *context, const json_t *j, moment_t what, uint32_t c)
{
    search_t *a = context;
    int depth = j->depth, part = depth > 1 ? j->at[2] : OTHER;
    if (depth == 1) {
        a->strange &= what != OPENS || !json_list(j);
        return;
    }
    if (a->count == HITS || a->strange)
        return;
    hit_t *h = &a->hits[a->count];
    if (depth == 2 && what == OPENS)
        *h = (hit_t){0};
    else if (depth == 2 && what == CLOSES) {
        char domain[TITLE_SIZE];
        if (!json_list(j) && !headless(h) && !turned_away(h->title) &&
            domain_of(domain, sizeof domain, h->url))
            a->count++;
    } else if (depth == 2 && part == URL) {
        char bytes[5] = "";
        if (what == BEGINS)
            h->url[0] = h->cut = 0;
        else if (what == CHARACTER && (c <= ' ' || c == 0x7f))
            percent(bytes, (uint8_t)c); /* Not in a host, which is then none. */
        else if (what == CHARACTER)
            bytes[utf8(bytes, c)] = 0;
        add_address(h->url, &h->cut, bytes);
    } else if (part == TITLE || part == EXTRACT) {
        if (depth == 3 && what == OPENS && part == TITLE)
            clean_start(&a->cleaner, h->title, sizeof h->title);
        else if (depth == 3 && what == OPENS)
            clean_start(&a->cleaner, h->about, sizeof h->about);
        else if (depth == 3 && what == CLOSES)
            clean_end(&a->cleaner);
        else if (depth == 4 && what == CHARACTER && j->at[4] == VALUE)
            clean(&a->cleaner, c);
    }
}
static void mwmbl_start(search_t *a)
{
    a->strange = true; /* Until a list opens. */
    json_start(&a->json, mwmbl_event, a);
}
static void feed(search_t *a, const char *piece, size_t n)
{
    json_feed(&a->json, piece, n);
}
static bool whole(const search_t *a)
{
    return json_whole(&a->json) && !a->strange;
}
static const source_t mwmbl = {"Mwmbl", mwmbl_url, mwmbl_start, feed, whole};

/* ---- Wikipedia: the beginning of the article that has the question as its title ---- */

static const char *wiki_language(void)
{
    const char *l = os_language();
    return !strcmp(l, "de") || !strcmp(l, "es") || !strcmp(l, "fr") || !strcmp(l, "pl") || !strcmp(l, "ru") ? l : "en";
}
static bool wiki_url(char *out, size_t room, const char *question)
{
    snprintf(out, room,
             "https://%s.wikipedia.org/w/api.php?action=query&format=json&formatversion=2"
             "&redirects=1&prop=extracts%%7Cpageprops&ppprop=disambiguation&exintro=1"
             "&explaintext=1&exchars=400&titles=",
             wiki_language());
    /* This sign would part two titles. */
    return !strchr(question, '|') && add_question(out, room, question);
}
static void wiki_event(void *context, const json_t *j, moment_t what, uint32_t c)
{
    search_t *a = context;
    if (a->found || j->depth < 4 || j->at[1] != QUERY || j->at[2] != PAGES)
        return;
    if (j->depth == 5) {
        a->ambiguous |= j->at[4] == PAGEPROPS && j->at[5] == DISAMBIGUATION;
        return;
    }
    if (j->depth > 5)
        return;
    int name = j->at[4];
    if (what == OPENS) {
        a->titled = a->ambiguous = false;
        a->summary.about[0] = 0;
    } else if (what == CLOSES)
        a->found = a->titled && !a->ambiguous && a->summary.about[0];
    else if (name == TITLE) {
        char bytes[5], coded[13] = "";
        if (what == BEGINS) {
            clean_start(&a->cleaner, a->summary.title, sizeof a->summary.title);
            a->summary.cut = false;
            snprintf(a->summary.url, sizeof a->summary.url, "https://%s.wikipedia.org/wiki/",
                     wiki_language());
        } else if (what == CHARACTER) {
            bytes[utf8(bytes, c == ' ' ? '_' : c)] = 0;
            add_question(coded, sizeof coded, bytes);
            add_address(a->summary.url, &a->summary.cut, coded);
            clean(&a->cleaner, c);
        } else {
            clean_end(&a->cleaner);
            a->titled = a->summary.title[0];
        }
    } else if (name == EXTRACT) {
        if (what == BEGINS)
            clean_start(&a->cleaner, a->summary.about, sizeof a->summary.about);
        else if (what == CHARACTER)
            clean(&a->cleaner, c);
        else
            clean_end(&a->cleaner);
    }
}
static void wiki_start(search_t *a)
{
    a->strange = a->found = a->titled = a->ambiguous = false;
    json_start(&a->json, wiki_event, a);
}
static const source_t wikipedia = {"Wikipedia", wiki_url, wiki_start, feed, whole};
