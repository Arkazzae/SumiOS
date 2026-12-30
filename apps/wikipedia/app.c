/* Wikipedia: search over Wi-Fi, read, and keep what was read on the card. */
#include "look.h"

static const char languages[][3] = {"en", "pl", "de", "fr", "es", "it", "uk", "ru"};
enum { LANGUAGES = sizeof languages / sizeof *languages };

/* What a request needs beside the app, from docs/reference/http.md. */
_Static_assert(sizeof(wiki_t) + URL + sizeof AGENT + PIECE <= 55000, "no room for a request");
_Static_assert(sizeof(wiki_t) <= OS_MEMORY_MAX, "too much memory");

static int language_index(const char *code)
{
    for (int i = 0; i < LANGUAGES; i++)
        if (!strncmp(languages[i], code, 2))
            return i;
    return -1;
}

static void start(void *app, int64_t now)
{
    wiki_t *a = app;
    char code[3] = "";
    int i = os_load("lang", code, 2) == 2 ? language_index(code) : -1;
    if (i < 0)
        i = language_index(os_language());
    strcpy(a->lang, languages[i < 0 ? 0 : i]);
    a->outcome = EMPTY;
    a->volume = a->before = -1;
    a->stale = true;
    rescan(a, now);
    os_typing(true);
}
static void finish(void *app)
{
    wiki_t *a = app;
    cancel(a);
    clear_article(a);
    if (a->folder)
        os_folder_close(a->folder);
    a->folder = NULL;
    os_typing(false);
}

/* ---- Keys ---- */

static void next_language(wiki_t *a, int64_t now)
{
    strcpy(a->lang, languages[step(language_index(a->lang), 1, LANGUAGES)]);
    os_save("lang", a->lang, 2);
    a->nets = 0; /* Their numbers are those of the other Wikipedia. */
    a->asked[0] = 0;
    a->offline = false;
    a->volume = a->before = -1;
    rescan(a, now);
    typed(a, now);
}
static void enter(wiki_t *a, int64_t now)
{
    char query[QUERY];
    if (trimmed(a, query)) {
        if (a->rows)
            open_row(a, row_at(a, a->row), now);
        else if (!a->request)
            search(a, now);
    } else if (a->row && a->row <= a->recents) {
        row_t r = {.copy = true, .set = -1};
        copy_text(r.title, sizeof r.title, a->recent[a->row - 1].title);
        open_row(a, &r, now);
    } else
        open_row(a, NULL, now);
}
static bool search_key(wiki_t *a, const os_key_t *k, int64_t now)
{
    bool press = k->kind == OS_PRESS;
    int dir = arrow(k->code);
    if (k->code == OS_KEY_ESC) {
        if (press && !*a->query)
            return false;
        if (press) {
            a->query[0] = 0;
            typed(a, now);
        }
    } else if (k->code == OS_KEY_TAB) {
        if (press)
            next_language(a, now);
    } else if (k->code == OS_KEY_ENTER) {
        if (press)
            enter(a, now);
    } else if (dir) {
        int row = a->row + dir;
        if (row >= 0 && row < list_count(a)) {
            a->row = row;
            a->stale = true;
        }
    } else if (edit(a->query, sizeof a->query, k, false))
        typed(a, now);
    return true;
}
static void contents_key(wiki_t *a, const os_key_t *k)
{
    int dir = arrow(k->code), row = a->pick + dir;
    if (dir) {
        if (row >= 0 && row <= listed_count(a))
            a->pick = row;
    } else if (k->kind != OS_PRESS)
        return;
    else if (k->code == OS_KEY_ESC || k->code == OS_KEY_TAB)
        a->contents = false;
    else if (k->code == OS_KEY_ENTER) {
        const head_t *h = listed_at(a, a->pick);
        a->contents = false;
        jump(a, h ? h->at : 0);
    }
    a->stale = true;
}
static void article_key(wiki_t *a, const os_key_t *k, int64_t now)
{
    bool press = k->kind == OS_PRESS;
    if (k->code == OS_KEY_ESC) {
        if (press)
            leave_article(a);
    } else if (a->state != FOUND) {
        if (press && k->code == OS_KEY_ENTER && a->state != WAITING &&
            (a->state != NOTHING || a->random))
            get_article(a, now);
    } else if (press && k->code == OS_KEY_ENTER && torn(a)) {
        a->random &= !a->article.id; /* The same one again. */
        get_article(a, now);
    } else if (arrow(k->code) > 0 || k->code == ' ')
        forward(a, now);
    else if (arrow(k->code) < 0)
        backward(a);
    else if (press && k->code == OS_KEY_ENTER && listed_count(a)) {
        a->contents = a->stale = true;
        a->turning = false;
        a->pick = section_now(a);
    }
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    wiki_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    if (!a->reading)
        return search_key(a, k, now);
    if (a->contents)
        contents_key(a, k);
    else
        article_key(a, k, now);
    return true;
}

/* ---- The picture ---- */

static void sooner(int64_t *next, int64_t at)
{
    if (at < *next)
        *next = at;
}
/* The volume of the first letter that was typed, or of the article that is awaited. Until a random
 * one has a name, one volume after another comes out. */
static void pull_volume(wiki_t *a, int64_t now)
{
    static const uint8_t any[] = {4, 9, 1, 7, 11, 3, 8, 0, 6, 2, 10, 5};
    char query[QUERY];
    outcome_t how = a->reading ? a->state : a->outcome;
    int v = -1;
    if (how == OFFLINE)
        v = -1;
    else if (!a->reading)
        v = trimmed(a, query) ? volume_of(a, query) : -1;
    else if (a->article.title[0])
        v = volume_of(a, a->article.title);
    else if (how == WAITING)
        v = any[(now - a->said) / 320000 % 12];
    if (v != a->volume) {
        a->before = a->volume;
        a->volume = (int8_t)v;
        a->slid = now;
    }
}

/* What there is to do before drawing. Returns when to come back for it. */
static int64_t work(wiki_t *a, int64_t now)
{
    int64_t next = OS_NEVER;
    for (int i = 0; i < 3 && a->scan != SCANNED; i++)
        scan_card(a);
    if (a->scan != SCANNED)
        next = now;
    if (a->look)
        look_on_card(a);
    if (a->due && !a->reading) {
        if (now >= a->due)
            search(a, now);
        else
            next = a->due < next ? a->due : next;
    }
    if (a->request)
        sooner(&next, receive(a) ? now : now + POLL);
    if (a->reading && a->state == WAITING) {
        page_t p;
        if (lay(a, 0, &p))
            show_page(a, &p);
    }
    if (a->turning)
        forward(a, now);
    if (a->checking) {
        check_file(a);
        sooner(&next, now);
    }
    return next;
}

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    /* While a picture is drawn, the connection waits. */
    enum { FRAME = 33000 };
    wiki_t *a = app;
    int64_t next = work(a, now);
    if (!a->reading || (a->state != FOUND && (a->state != WAITING || long_wait(a, now)))) {
        pull_volume(a, now);
        if (a->slid) {
            a->stale = true;
            if (now >= a->slid + SLIDE)
                a->slid = 0;
            else
                sooner(&next, now);
        }
        if (!a->reading && !*a->query && a->scan != SCANNED)
            a->stale = true;
    }
    bool waits = a->reading ? a->turning || a->request : a->request != NO_REQUEST;
    bool late = long_wait(a, now);
    if (late != a->late)
        a->stale = true;
    a->late = late;
    if (waits && !late && a->said && now < a->said + UNSAID)
        sooner(&next, a->said + UNSAID);

    bool drawn = a->stale;
    if (a->stale) {
        if (a->contents)
            draw_contents(a, s);
        else if (a->reading)
            draw_article(a, s, now);
        else
            draw_search(a, s, now);
        a->stale = false;
    }
    if (late && (drawn || now >= a->frame)) {
        int64_t since = now - a->said - UNSAID;
        if (!a->reading)
            runner(s, 13, 34, 214, 2, BAND, since);
        else if (a->turning)
            runner(s, LEFT, FOOTER, COLUMN, 1, RULE, since);
        else
            runner(s, LEFT, title_rule(&a->article), COLUMN, 1, RULE, since);
        a->frame = now + FRAME;
    }
    if (late)
        sooner(&next, a->frame);
    return next;
}

const os_app_t app_wikipedia = {SUMIOS_API, sizeof(wiki_t), start, finish, key, draw};
