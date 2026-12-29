/* Web Search: a question to Mwmbl and Wikipedia, and the address of a result as a code for a
 * phone. */
#include "look.h"

/* What a request needs beside the app, from docs/reference/http.md. */
_Static_assert(sizeof(search_t) + 512 + PIECE <= 55000, "no room for a request");
_Static_assert(sizeof(search_t) <= 20 << 10, "more memory than planned");

static void start(void *app, int64_t now)
{
    search_t *a = app;
    (void)now;
    a->at = -1;
    a->stale = true;
    load_recent(a);
    os_typing(true);
}
static void finish(void *app)
{
    cancel(app);
    os_typing(false);
}

/* ---- Keys ---- */

static void to_field(search_t *a)
{
    cancel(a);
    show(a, FIELD);
    a->at = -1;
    os_typing(true);
}
static bool types(const os_key_t *k)
{
    char bytes[3];
    return k->code == OS_KEY_BACKSPACE || os_key_text(k, bytes);
}
static bool field_key(search_t *a, const os_key_t *k, int64_t now)
{
    bool press = k->kind == OS_PRESS;
    int dir = arrow(k->code);
    a->stale = true;
    if (k->code == OS_KEY_ESC) {
        if (press && !*a->query)
            return false;
        if (press)
            a->query[0] = 0;
    } else if (k->code == OS_KEY_ENTER) {
        if (press && a->at >= 0)
            copy_text(a->query, sizeof a->query, a->recent[a->at]);
        if (press)
            ask(a, now);
    } else if (dir) {
        if (!*a->query && a->at + dir >= -1 && a->at + dir < a->recents)
            a->at += dir;
    } else if (k->code == OS_KEY_BACKSPACE && a->at >= 0) {
        if (press) {
            forget_recent(a, a->at);
            save_recent(a);
            if (a->at == a->recents)
                a->at--;
        }
    } else if (edit(a->query, sizeof a->query, k, false))
        a->at = -1;
    return true;
}
/* The question is on the screen, and typing goes on with it. */
static void asked_key(search_t *a, const os_key_t *k, int64_t now)
{
    bool press = k->kind == OS_PRESS;
    if (k->code == OS_KEY_ESC) {
        if (press)
            to_field(a);
    } else if (k->code == OS_KEY_ENTER) {
        if (press && a->screen != WAITING)
            ask(a, now);
    } else if (types(k)) {
        to_field(a);
        field_key(a, k, now);
    }
}
static void open_hit(search_t *a)
{
    bool cut = a->at < 0 ? a->summary.cut : a->hits[a->at].cut;
    a->down = 0;
    a->touched = true;
    a->coded = !cut && encode(&a->qr, a->at < 0 ? a->summary.url : a->hits[a->at].url);
    show(a, HIT);
    os_typing(false);
}
static void list_key(search_t *a, const os_key_t *key, int64_t now)
{
    const os_key_t k = list_key_of(key);
    int dir = arrow(k.code);
    if (dir) {
        a->touched = a->stale = true;
        choose(a, dir);
    } else if (k.code == OS_KEY_ENTER) {
        if (k.kind == OS_PRESS)
            open_hit(a);
    } else
        asked_key(a, &k, now);
}
static void hit_key(search_t *a, const os_key_t *k)
{
    enum { STEP = 30 };
    int dir = arrow(k->code);
    if (dir && a->screen == HIT) {
        a->down += dir * STEP; /* Drawing knows where the text ends. */
        a->down = a->down < 0 ? 0 : a->down;
        a->stale = true;
    } else if (k->kind != OS_PRESS)
        return;
    else if (k->code == OS_KEY_ESC)
        show(a, a->screen == CODE ? HIT : LIST);
    else if (k->code == OS_KEY_ENTER && a->coded)
        show(a, a->screen == CODE ? HIT : CODE);
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    search_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    if (a->screen == FIELD)
        return field_key(a, k, now);
    if (a->screen == LIST)
        list_key(a, k, now);
    else if (a->screen == HIT || a->screen == CODE)
        hit_key(a, k);
    else
        asked_key(a, k, now);
    return true;
}

/* ---- The picture ---- */

static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    enum { FRAME = 33000 };
    search_t *a = app;
    receive(a);
    int64_t next = a->from ? now + POLL : OS_NEVER;
    if (a->screen == WAITING) {
        /* Most answers come before the light has to move. */
        int64_t since = now - a->said - UNSAID;
        if (since < 0)
            return next < a->said + UNSAID ? next : a->said + UNSAID;
        if (now >= a->frame) {
            draw_waiting(s, a->asked, since);
            a->frame = now + FRAME;
        }
        return a->frame; /* Looks for the answer as often. */
    }
    if (!a->stale)
        return next;
    a->stale = false;
    switch (a->screen) {
    case LIST:
        draw_list(s, a);
        break;
    case HIT:
        draw_hit(s, a);
        break;
    case CODE:
        draw_code(s, a);
        break;
    case NOTHING:
        draw_nothing(s, a->asked);
        break;
    case OFFLINE:
        draw_offline(s, a->asked);
        break;
    case REFUSED:
        draw_refused(s, a->asked);
        break;
    case FAILED:
        draw_failed(s, a->asked);
        break;
    default:
        draw_start(s, a);
    }
    return next;
}

const os_app_t app_search = {SUMIOS_API, sizeof(search_t), start, finish, key, draw};
