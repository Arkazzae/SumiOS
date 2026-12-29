/* Looking for articles: on the card at once, in Wikipedia after a pause in typing. */
#pragma once
#include "page.h"

#define AGENT "User-Agent: SumiOS-Wikipedia/2.0 (+https://github.com/Arkazzae/SumiOS)\r\n"
enum { PAUSE = 450000, POLL = 20000, URL = 512, KEPT = 2 };

static void close_file(os_file_t **file)
{
    if (*file)
        os_close(*file);
    *file = NULL;
}

/* ---- Files of articles, made by tools/wiki.py ---- */

typedef struct {
    char title[96];
    uint32_t offset, size;
} entry_t;
_Static_assert(sizeof(entry_t) == 104, "SWK index");

/* The order of the index: case does not count, marks do. */
static uint32_t in_order(const char **p, const char *end)
{
    uint32_t c = folded(gfx_utf8(p, end));
    switch (c) {
    case 0x104:
    case 0x106:
    case 0x118:
    case 0x141:
    case 0x143:
    case 0x15a:
    case 0x179:
    case 0x17b:
        return c + 1;
    case 0xd3:
        return 0xf3;
    default:
        return c;
    }
}
/* Zero also includes longer titles with the requested prefix. */
static int compare(const char *title, const char *query)
{
    const char *x = title + strlen(title), *y = query + strlen(query);
    while (query < y) {
        if (title == x)
            return -1;
        int diff = (int)in_order(&title, x) - (int)in_order(&query, y);
        if (diff)
            return diff;
    }
    return 0;
}
static bool entry(os_file_t *file, uint32_t bytes, uint32_t count, uint32_t i, entry_t *e)
{
    return i < count && os_seek(file, 8 + i * sizeof *e) &&
           os_read(file, e, sizeof *e) == sizeof *e && e->title[0] && !e->title[95] &&
           valid_utf8(e->title, strlen(e->title)) && e->size && e->size <= WINDOW &&
           e->offset >= 8 + count * sizeof *e && e->offset <= bytes && e->size <= bytes - e->offset;
}
static bool have_local(const wiki_t *a, const char *title)
{
    for (int i = 0; i < a->locals; i++)
        if (!strcmp(a->local[i].title, title))
            return true;
    return false;
}
/* Adds the titles of one file that begin with the query. A broken file adds none. */
static void look_in_set(wiki_t *a, int set, const char *query)
{
    char path[PATH], magic[4];
    uint32_t count, bytes = a->sets[set].bytes, locals = a->locals;
    snprintf(path, sizeof path, "/wiki/%s", a->sets[set].name);
    os_file_t *file = os_open(path, OS_READ);
    if (!file)
        return;
    entry_t e;
    bool good = os_read(file, magic, 4) == 4 && !memcmp(magic, "SWK1", 4) &&
                os_read(file, &count, 4) == 4 && count && count <= (bytes - 8) / sizeof e;
    uint32_t lo = 0, hi = good ? count : 0;
    while (lo < hi && good) {
        uint32_t mid = lo + (hi - lo) / 2;
        good = entry(file, bytes, count, mid, &e);
        if (good && compare(e.title, query) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (; good && lo < count && a->locals < ROWS; lo++) {
        good = entry(file, bytes, count, lo, &e);
        if (!good || compare(e.title, query))
            break;
        if (have_local(a, e.title))
            continue;
        row_t *r = &a->local[a->locals++];
        *r = (row_t){.set = (int8_t)set, .offset = e.offset, .size = e.size};
        copy_text(r->title, sizeof r->title, e.title);
        copy_text(r->about, sizeof r->about, a->sets[set].name);
        r->about[strlen(r->about) - 4] = 0;
    }
    if (!good)
        a->locals = (uint8_t)locals;
    os_close(file);
}

/* ---- What the card has ---- */

static bool ends_in(const char *name, const char *end)
{
    size_t n = strlen(name), k = strlen(end);
    if (n <= k || name[0] == '.')
        return false;
    for (size_t i = 0; i < k; i++)
        if (lower((unsigned char)name[n - k + i]) != end[i])
            return false;
    return true;
}
static void rescan(wiki_t *a, int64_t now)
{
    if (a->folder)
        os_folder_close(a->folder);
    a->folder = NULL;
    a->scan = a->set_count ? SCAN_RECENT : SCAN_SETS;
    a->scan_since = now;
    a->scan_at = 0;
    a->recents = 0;
}
static void take_file(wiki_t *a, os_entry_t *e)
{
    size_t n = strlen(e->name);
    if (e->folder || !e->size || !valid_utf8(e->name, n))
        return;
    if (a->scan == SCAN_SETS) {
        if (a->set_count < SETS && n < sizeof a->sets->name && e->size > 8 &&
            ends_in(e->name, ".swk")) {
            strcpy(a->sets[a->set_count].name, e->name);
            a->sets[a->set_count++].bytes = e->size;
        }
    } else if (n - 4 < TITLE_SIZE && ends_in(e->name, ".txt")) {
        e->name[n - 4] = 0;
        remember(a, e->name, e->changed);
    }
}
/* The title in the first line, where the name of the file could not hold it. */
static void full_title(recent_t *r, const wiki_t *a)
{
    char path[PATH], text[TITLE_SIZE + 8], name[TITLE_SIZE];
    copy_path(a, path, r->title);
    os_file_t *file = os_open(path, OS_READ);
    size_t n = file ? os_read(file, text, sizeof text - 1) : 0;
    close_file(&file);
    text[n] = 0;
    size_t end = strcspn(text, "\n");
    if (end < 5 || !text[end] || strncmp(text, "= ", 2) || strncmp(text + end - 2, " =", 2))
        return;
    text[end - 2] = 0;
    file_name(name, text + 2);
    if (!strcmp(name, r->title) && valid_utf8(text + 2, end - 4))
        copy_text(r->title, sizeof r->title, text + 2);
}
static void scan_card(wiki_t *a)
{
    if (a->scan == SCAN_NAMES) {
        for (int i = 0; i < 4 && a->scan_at < a->recents; a->scan_at++)
            if (strchr(a->recent[a->scan_at].title, '_')) {
                full_title(&a->recent[a->scan_at], a);
                i++;
            }
        if (a->scan_at == a->recents) {
            a->scan = SCANNED;
            a->look = a->stale = true;
        }
        return;
    }
    if (!a->folder) {
        char path[16];
        snprintf(path, sizeof path, a->scan == SCAN_SETS ? "/wiki" : "/wiki/%s", a->lang);
        a->folder = os_folder_open(path);
    }
    os_entry_t e;
    for (int i = 0; a->folder && i < 8; i++) {
        if (os_folder_next(a->folder, &e))
            take_file(a, &e);
        else {
            os_folder_close(a->folder);
            a->folder = NULL;
        }
    }
    if (!a->folder)
        a->scan++;
}

/* ---- The rows ---- */

static size_t trimmed(const wiki_t *a, char out[QUERY])
{
    const char *q = a->query + strspn(a->query, " ");
    size_t n = strlen(q);
    while (n && q[n - 1] == ' ')
        n--;
    memcpy(out, q, n);
    out[n] = 0;
    return n;
}
static row_t *row_at(wiki_t *a, int i)
{
    int k = a->shown[i];
    return k < ROWS ? &a->local[k] : &a->net[k - ROWS];
}
/* Those of the card first, then those of Wikipedia. A title in both appears once. */
static void compose(wiki_t *a)
{
    bool hidden[ROWS] = {false};
    a->rows = 0;
    for (int i = 0; i < a->locals && i < a->keep; i++) {
        for (int k = 0; k < a->nets; k++)
            if (!strcmp(a->net[k].title, a->local[i].title)) {
                a->local[i].id = a->net[k].id;
                strcpy(a->local[i].about, a->net[k].about);
                hidden[k] = true;
            }
        a->shown[a->rows++] = (uint8_t)i;
    }
    for (int k = 0; k < a->nets && a->rows < ROWS; k++)
        if (!hidden[k])
            a->shown[a->rows++] = (uint8_t)(ROWS + k);
    if (a->row >= a->rows && *a->query)
        a->row = 0;
    a->stale = true;
}
static void look_on_card(wiki_t *a)
{
    char query[QUERY];
    a->look = false;
    a->locals = 0;
    if (trimmed(a, query)) {
        for (int i = 0; i < a->recents && a->locals < ROWS; i++)
            if (has(a->recent[i].title, query)) {
                row_t *r = &a->local[a->locals++];
                *r = (row_t){.copy = true, .set = -1};
                copy_text(r->title, sizeof r->title, a->recent[i].title);
                copy_text(r->about, sizeof r->about, T(ON_CARD));
            }
        for (int i = 0; i < a->set_count; i++)
            look_in_set(a, i, query);
    }
    compose(a);
}

/* ---- Requests ---- */

static void cancel(wiki_t *a)
{
    if (a->request)
        os_cancel();
    a->request = NO_REQUEST;
}
static void encode(char *dst, const char *text)
{
    static const char digits[] = "0123456789ABCDEF";
    for (; *text; text++) {
        unsigned b = (unsigned char)*text;
        if ((b >= '0' && b <= '9') || (lower((int)b) >= 'a' && lower((int)b) <= 'z'))
            *dst++ = (char)b;
        else {
            *dst++ = '%';
            *dst++ = digits[b >> 4];
            *dst++ = digits[b & 15];
        }
    }
    *dst = 0;
}

static void add_utf8(char *to, size_t room, uint32_t c)
{
    char bytes[4];
    size_t n = strlen(to), k = utf8(bytes, c);
    /* A longer text ends here, and nothing shorter follows. */
    if (c >= 32 && n + 4 < room) {
        memcpy(to + n, bytes, k);
        to[n + k] = 0;
    }
}
static void article_event(void *context, member_t m, moment_t what, uint32_t c)
{
    wiki_t *a = context;
    row_t *r = &a->article;
    if (m == PROBLEM)
        a->problem = true;
    else if (m == PAGES)
        a->listed = true;
    else if (m == NUMBER && !r->id)
        r->id = c;
    else if (m == NAME && a->random && !a->in_text) {
        if (what == BEGINS)
            r->title[0] = 0;
        else if (what == CHARACTER)
            add_utf8(r->title, sizeof r->title, c);
        a->stale = true;
    } else if (m == EXTRACT) {
        if (what == BEGINS && !a->in_text) {
            a->in_text = true;
            begin_part(a);
        } else if (what == CHARACTER)
            filter(a, c);
    }
}
static void search_event(void *context, member_t m, moment_t what, uint32_t c)
{
    wiki_t *a = context;
    row_t *r = a->fresh ? &a->rows_to_be[a->fresh - 1] : NULL;
    if (m == PROBLEM)
        a->problem = true;
    else if (m == PAGES)
        a->listed = true;
    else if (m == NUMBER && a->fresh < ROWS)
        a->rows_to_be[a->fresh++] = (row_t){.id = c, .set = -1};
    else if (r && what == CHARACTER && (m == NAME || m == ABOUT))
        add_utf8(m == NAME ? r->title : r->about, m == NAME ? sizeof r->title : sizeof r->about, c);
}

static int ask(wiki_t *a, request_t kind)
{
    char url[URL + 1];
    if (kind == ARTICLE) {
        char which[56] = "generator=random&grnnamespace=0&grnlimit=1";
        if (!a->random)
            snprintf(which, sizeof which, "pageids=%lu", (unsigned long)a->article.id);
        snprintf(url, sizeof url,
                 "https://%s.wikipedia.org/w/api.php?action=query&format=json&formatversion=2"
                 "&prop=extracts&explaintext=1&exsectionformat=wiki&%s",
                 a->lang, which);
    } else {
        char query[3 * QUERY];
        encode(query, a->asked);
        snprintf(url, sizeof url, "https://%s.wikipedia.org/w/rest.php/v1/search/%s?q=%s&limit=%d",
                 a->lang, kind == TITLES ? "title" : "page", query, ROWS);
    }
    a->answered = a->problem = a->listed = false;
    a->fresh = 0;
    members_start(&a->members, kind == ARTICLE ? article_event : search_event, a);
    int r =
        os_http_stream(&(os_http_t){.method = "GET", .url = url, .headers = AGENT, .limit = PIECE},
                       kind == ARTICLE ? ARTICLE_MAX : SEARCH_MAX);
    a->request = r == OS_PENDING ? kind : NO_REQUEST;
    return r;
}

static outcome_t meaning(int result, int status)
{
    return result == OS_OFFLINE                              ? OFFLINE
           : status == 429 || status == 500 || status == 503 ? BUSY
                                                             : FAILED;
}
static void searched(wiki_t *a, outcome_t outcome)
{
    a->offline = outcome == OFFLINE;
    char chosen[TITLE_SIZE] = "";
    if (a->row && a->row < a->rows)
        strcpy(chosen, row_at(a, a->row)->title);
    a->nets = 0;
    if (outcome == FOUND) {
        memcpy(a->net, a->rows_to_be, a->fresh * sizeof *a->net);
        a->nets = a->fresh;
    }
    a->outcome = outcome;
    if (a->nets)
        a->keep = (uint8_t)(a->row + 1 > KEPT ? a->row + 1 : KEPT);
    compose(a);
    /* The highlighted title stays so when it is there. */
    a->row = 0;
    for (int i = 0; *chosen && i < a->rows; i++)
        if (!strcmp(row_at(a, i)->title, chosen))
            a->row = i;
}
static void search(wiki_t *a, int64_t now)
{
    a->due = 0;
    cancel(a);
    if (!trimmed(a, a->asked))
        return;
    a->outcome = WAITING;
    a->said = now;
    a->stale = true;
    int r = ask(a, TITLES);
    if (r != OS_PENDING)
        searched(a, meaning(r, 0));
}

/* After every change of the query. */
static void typed(wiki_t *a, int64_t now)
{
    char query[QUERY];
    a->row = 0;
    if (!trimmed(a, query)) {
        cancel(a);
        a->due = 0;
        a->nets = a->locals = 0;
        a->asked[0] = 0;
        a->outcome = EMPTY;
        compose(a);
        return;
    }
    a->stale = true;
    if (!strcmp(query, a->asked) && !a->due && a->outcome != EMPTY)
        return; /* Only a space more. */
    cancel(a);
    a->keep = ROWS;
    a->outcome = WAITING;
    a->said = 0;
    a->due = now + PAUSE;
    look_on_card(a);
}

/* ---- Articles ---- */

/* The text is complete, or what there is of it. */
static void finish_article(wiki_t *a)
{
    char text[96];
    filter_end(a);
    if (!a->total) {
        a->state = NOTHING;
        a->stale = true;
        return;
    }
    a->done = true;
    snprintf(text, sizeof text, "%s: %s.wikipedia.org, CC\u00a0BY-SA\u00a04.0\n", T(SOURCE),
             a->lang);
    emit(a, text, strlen(text));
    snprintf(text, sizeof text, "https://%s.wikipedia.org/?curid=%lu\n", a->lang,
             (unsigned long)a->article.id);
    emit(a, text, strlen(text));
    a->filed = keep(a);
    if (a->overflow && !a->filed)
        cut_short(a, T(NEEDS_CARD));
    a->stale = true;
}
/* The request has failed. The page on the screen stays, and the text up to there. */
static void lost_article(wiki_t *a, outcome_t why)
{
    a->offline = why == OFFLINE;
    a->stale = true;
    if (a->state == FOUND && a->page.from) {
        drop_part(a);
        cut_short(a, T(BROKEN_OFF));
        return;
    }
    if (!a->random && (open_copy(a) || open_set(a)))
        return;
    if (a->size) { /* Something has arrived, and nothing better is on the card. */
        drop_part(a);
        cut_short(a, T(BROKEN_OFF));
        return;
    }
    clear_article(a);
    a->state = why;
}
static void get_article(wiki_t *a, int64_t now)
{
    clear_article(a);
    a->said = now;
    a->stale = true;
    if (a->random)
        a->article = (row_t){.set = -1};
    int r = ask(a, ARTICLE);
    if (r != OS_PENDING)
        lost_article(a, meaning(r, 0));
}
static void open_row(wiki_t *a, const row_t *r, int64_t now)
{
    if (a->request) {
        cancel(a);
        a->due = now; /* On the way back. */
    }
    a->random = !r;
    a->article = r ? *r : (row_t){.set = -1};
    if (r && !r->id)
        a->article.about[0] = 0; /* It only says where the text is. */
    a->reading = a->stale = true;
    os_typing(false);
    if (r && (!r->id || a->offline) && (open_copy(a) || open_set(a)))
        return;
    if (r && !r->id) {
        a->state = NOTHING;
        return;
    }
    get_article(a, now);
}
static void leave_article(wiki_t *a)
{
    cancel(a);
    clear_article(a);
    a->reading = false;
    a->stale = true;
    os_typing(true);
}

/* One piece of an answer. True when there may be more at once. */
static bool receive(wiki_t *a)
{
    os_http_meta_t meta = {0};
    int n = os_http_read(a->piece, PIECE, &meta);
    if (n == OS_PENDING)
        return false;
    bool article = a->request == ARTICLE;
    if (n > 0 && (a->answered || meta.status == 200)) {
        a->answered = true;
        members_feed(&a->members, a->piece, (size_t)n);
        if (article && a->overflow && !a->out) { /* Nowhere to put the rest. */
            cancel(a);
            cut_short(a, T(NEEDS_CARD));
            a->stale = true;
        }
        return true;
    }
    request_t kind = a->request;
    if (n > 0)
        os_cancel();
    a->request = NO_REQUEST;
    bool whole = !n && (a->answered || meta.status == 200) && members_end(&a->members);
    outcome_t why = whole && a->problem ? BUSY : meaning(n, n < 0 ? 0 : meta.status);
    whole = whole && !a->problem && a->listed;
    if (article) {
        if (whole) {
            a->offline = false;
            finish_article(a);
        } else
            lost_article(a, why);
    } else if (!whole)
        searched(a, why);
    else if (a->fresh)
        searched(a, FOUND);
    else if (kind == TITLES) {
        int r = ask(a, WORDS);
        if (r != OS_PENDING)
            searched(a, meaning(r, 0));
    } else
        searched(a, NOTHING);
    return true;
}
