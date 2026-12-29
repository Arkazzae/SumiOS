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

/* The host without `www.`, the name of a user and the port, in lower case. False when the address
 * is not one of the web. */
static bool domain_of(char *out, size_t room, const char *url)
{
    static const char scheme[] = "https://";
    size_t n = 0;
    out[0] = 0;
    while (n < 4 && lower(url[n]) == scheme[n])
        n++;
    if (n < 4)
        return false;
    n += lower(url[n]) == 's';
    if (strncmp(url + n, "://", 3))
        return false;
    const char *host = url + n + 3, *end = host + strcspn(host, "/\\?#");
    for (const char *p = host; p < end; p++)
        if (*p == '@')
            host = p + 1;
    const char *port = *host == '[' ? memchr(host, ']', (size_t)(end - host)) : host;
    port = port ? memchr(port, ':', (size_t)(end - port)) : NULL;
    end = port ? port : end;
    while (end > host && end[-1] == '.')
        end--;
    if (end - host > 4 && lower(host[0]) == 'w' && lower(host[1]) == 'w' && lower(host[2]) == 'w' &&
        host[3] == '.')
        host += 4;
    char raw[ADDRESS];
    n = 0;
    while (host < end)
        raw[n++] = (char)lower(*host++);
    raw[n] = 0;
    tidy(out, room, raw);
    return n > 0;
}

/* ---- Mwmbl: a list of results, whose texts come in parts of ordinary and bold letters ---- */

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
    if (a->count == HITS)
        return;
    hit_t *h = &a->hits[a->count];
    if (depth == 2 && what == OPENS)
        *h = (hit_t){0};
    else if (depth == 2 && what == CLOSES) {
        char domain[TITLE_SIZE];
        if (!json_list(j) && domain_of(domain, sizeof domain, h->url)) {
            if (!h->title[0])
                copy_text(h->title, sizeof h->title, domain);
            a->count++;
        }
    } else if (depth == 2 && part == URL) {
        char bytes[5] = "";
        if (what == BEGINS)
            h->url[0] = h->cut = 0;
        else if (what == CHARACTER && c == ' ')
            percent(bytes, ' ');
        else if (what == CHARACTER && c > ' ' && c != 0x7f)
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
    return !strcmp(l, "pl") || !strcmp(l, "ru") ? l : "en";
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
