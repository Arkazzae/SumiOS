/* One question: the list first, then the one request to Wikipedia. */
#pragma once
#include "sources.h"

enum { POLL = 20000, SUMMARY = 55, HIT_ROW = 37 };

/* ---- The last questions ---- */

static bool save_recent(const search_t *a)
{
    char all[RECENT * QUESTION];
    size_t n = 0;
    for (int i = 0; i < a->recents; i++) {
        size_t k = strlen(a->recent[i]);
        if (i)
            all[n++] = '\n';
        memcpy(all + n, a->recent[i], k);
        n += k;
    }
    if (n)
        return os_save("asked", all, n);
    os_forget("asked");
    return true;
}
static void load_recent(search_t *a)
{
    char all[RECENT * QUESTION + 1];
    size_t n = os_load("asked", all, sizeof all - 1);
    n = n < sizeof all ? n : 0;
    all[n] = 0;
    a->recents = 0;
    if (!valid_utf8(all, n))
        return;
    for (char *p = all; *p && a->recents < RECENT;) {
        size_t k = strcspn(p, "\n");
        bool last = !p[k];
        p[k] = 0;
        if (k)
            copy_text(a->recent[a->recents++], QUESTION, p);
        p += k + !last;
    }
}
static void forget_recent(search_t *a, int i)
{
    memmove(a->recent[i], a->recent[i + 1], (size_t)(--a->recents - i) * QUESTION);
}
/* What somebody takes away must not come back, not even when the storage is full. */
static void remove_recent(search_t *a, int i)
{
    forget_recent(a, i);
    if (!save_recent(a)) {
        os_forget("asked");
        save_recent(a);
    }
}
static void remember(search_t *a, const char *question)
{
    int i = 0;
    while (i < a->recents && strcmp(a->recent[i], question))
        i++;
    if (i < a->recents)
        forget_recent(a, i);
    else if (a->recents == RECENT)
        a->recents--;
    memmove(a->recent[1], a->recent[0], a->recents * sizeof *a->recent);
    copy_text(a->recent[0], QUESTION, question);
    a->recents++;
    save_recent(a); /* When it is not kept, the list lasts until the app closes. */
}

/* ---- Requests ---- */

static void cancel(search_t *a)
{
    if (a->from)
        os_cancel();
    a->from = NULL;
}
static void show(search_t *a, screen_t screen)
{
    a->screen = screen;
    a->stale = true;
    if (screen == LIST)
        list_typing();
}
static void show_list(search_t *a)
{
    if (a->screen == WAITING) {
        a->at = a->summarized ? -1 : 0;
        show(a, LIST);
    }
    a->stale = true;
}

static void summary_ends(search_t *a, bool good)
{
    a->summarized = good;
    if (a->screen == WAITING) {
        if (good)
            show_list(a);
        else
            show(a, NOTHING);
    } else if (good) {
        if (a->touched)
            a->scroll += SUMMARY; /* The rows stay where they are, the summary is above. */
        else
            a->at = -1;
        a->stale = true;
    }
}
/* OS_PENDING when it is on its way. */
static int request(search_t *a, const source_t *from)
{
    char url[512 + 1];
    if (!from->url(url, sizeof url, a->asked))
        return OS_FAILED_REQUEST;
    a->status = 0;
    from->start(a);
    int r = os_http_stream(&(os_http_t){.method = "GET", .url = url, .limit = PIECE}, ANSWER_MAX);
    a->from = r == OS_PENDING ? from : NULL;
    return r;
}
static void ask_wikipedia(search_t *a)
{
    if (request(a, &wikipedia) != OS_PENDING)
        summary_ends(a, false);
}
/* `result` is 0 for the end of an answer, or an error. */
static void list_ends(search_t *a, int result, bool good)
{
    if (a->count)
        show_list(a);
    if (a->count ? result != OS_OFFLINE : good)
        ask_wikipedia(a);
    else if (!a->count)
        show(a, result == OS_OFFLINE                      ? OFFLINE
                : a->status >= 400 && a->status < 500 ? REFUSED
                                                          : FAILED);
}
static void ends(search_t *a, int result)
{
    const source_t *from = a->from;
    bool good = !result && a->status == 200 && from->whole(a);
    a->from = NULL;
    if (from == &wikipedia)
        summary_ends(a, good && a->found);
    else
        list_ends(a, result, good);
}
/* Nothing useful can follow. */
static bool hopeless(const search_t *a)
{
    return a->json.broken || (a->strange && a->json.depth);
}
static void receive(search_t *a)
{
    enum { AT_ONCE = 4 };
    for (int i = 0; a->from && i < AT_ONCE; i++) {
        os_http_meta_t meta = {0};
        int n = os_http_read(a->piece, PIECE, &meta);
        if (n == OS_PENDING)
            return;
        if (n >= 0 && !a->status)
            a->status = meta.status;
        if (n > 0 && a->status == 200) {
            a->from->feed(a, a->piece, (size_t)n);
            bool on = !hopeless(a);
            if (a->from == &wikipedia && on)
                continue;
            if (a->count >= FEW && a->screen == WAITING)
                show_list(a);
            if (a->screen == LIST)
                a->stale = true;
            if (a->count < HITS && on)
                continue;
        }
        if (n > 0)
            os_cancel(); /* The rest of the answer does not matter. */
        ends(a, n > 0 ? 0 : n);
    }
}

static void ask(search_t *a, int64_t now)
{
    const char *q = a->query + strspn(a->query, " ");
    size_t n = strlen(q);
    while (n && q[n - 1] == ' ')
        n--;
    if (!n)
        return;
    cancel(a);
    memcpy(a->asked, q, n);
    a->asked[n] = 0;
    remember(a, a->asked);
    a->count = 0;
    a->summarized = a->touched = false;
    a->scroll = 0;
    a->at = -1;
    a->said = a->frame = now;
    a->screen = WAITING; /* What is on the screen stays for the first moment. */
    a->stale = false;
    int r = request(a, &mwmbl);
    if (r != OS_PENDING)
        list_ends(a, r, false);
}
