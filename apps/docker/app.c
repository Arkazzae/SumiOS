#include "../common/hosts.h"
enum { ACTIONS = HOME + 1, CONFIRM, LOGS };
enum { LIST, READ, CONTROL };
typedef struct {
    hosts_t h;
    char data[6144], reply[6144], *rows[28 * 4];
    int count, selected, action, op, scroll;
    bool more;
    vacancy_t vacancy; /* Of the containers. */
} docker_t;
static char *entry(docker_t *a, int i)
{
    return a->rows[a->selected * 4 + i];
}
static const char *command(docker_t *a)
{
    if (a->action == 2)
        return "restart";
    return !strcmp(entry(a, 2), "running") ? "stop" : "start";
}
static const char *action_name(docker_t *a, int index)
{
    if (index == 0)
        return T(LOGS);
    if (index == 2)
        return T(RESTART);
    return !strcmp(entry(a, 2), "running") ? T(STOP) : T(START);
}
static void request(docker_t *a, int op)
{
    a->op = op;
    a->h.status = host_request(&a->h,
                               op == LIST   ? "list"
                               : op == READ ? "logs"
                                            : command(a),
                               op == LIST ? "" : entry(a, 0), sizeof a->reply);
}
static void finish(docker_t *a)
{
    int n = answer(a->reply, sizeof a->reply);
    a->h.status = n < 0 ? n : 0;
    if (n < 0)
        return;
    if (a->op == CONTROL) {
        a->h.screen = HOME;
        request(a, LIST);
        return;
    }
    if (a->op == READ) {
        a->h.screen = LOGS;
        a->scroll = 0;
        return;
    }
    int count = records(a->reply, 4, 28);
    if (count < 0) {
        a->h.status = OS_FAILED_REQUEST;
        return;
    }
    a->count = count;
    a->vacancy.known = true;
    if (a->selected >= count)
        a->selected = 0;
    memcpy(a->data, a->reply, n + 1);
    split(a->data, a->rows, count, 4);
}
static void open_host(docker_t *a)
{
    a->count = a->selected = 0;
    a->vacancy = (vacancy_t){0};
    request(a, LIST);
}
static void open_app(void *app, int64_t now)
{
    (void)now;
    list_hosts(&((docker_t *)app)->h);
}
static void close_app(void *app)
{
    os_cancel();
    erase(app, sizeof(docker_t));
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    docker_t *a = app;
    hosts_t *h = &a->h;
    if (k->kind == OS_RELEASE)
        return true;
    int c = lower(k->code), d = arrow(c);
    if (h->status == OS_PENDING) {
        if (c == OS_KEY_ESC) {
            os_cancel();
            h->status = 0;
        }
        return true;
    }
    h->status = 0;
    if (h->screen == HOSTS) {
        if (!hosts_key(h, c))
            return false;
        if (h->screen == HOME)
            open_host(a);
    } else if (c == OS_KEY_ESC)
        h->screen = h->screen == HOME ? HOSTS : h->screen == ACTIONS ? HOME : ACTIONS;
    else if (h->screen == HOME) {
        if (c == 'r' || (c == OS_KEY_ENTER && !a->count))
            request(a, LIST);
        else if (d)
            a->selected = step(a->selected, d, a->count);
        else if (c == OS_KEY_ENTER && a->count) {
            h->screen = ACTIONS;
            a->action = 0;
        }
    } else if (h->screen == ACTIONS) {
        if (d)
            a->action = step(a->action, d, 3);
        else if (c == OS_KEY_ENTER && k->kind == OS_PRESS) {
            if (!a->action)
                request(a, READ);
            else
                h->screen = CONFIRM;
        }
    } else if (h->screen == CONFIRM) {
        if (c == OS_KEY_ENTER && k->kind == OS_PRESS) {
            h->screen = ACTIONS;
            request(a, CONTROL);
        }
    } else if (d > 0 && a->more)
        a->scroll++;
    else if (d < 0 && a->scroll)
        a->scroll--;
    return true;
}
/* A freight container, or its place. */
static void container(gfx_surface_t *s, int x, int y, unsigned c, unsigned ribs, bool there)
{
    enum { Wide = 56, High = 33 };
    if (!there) {
        faint(s, x, y, Wide, High, 3, WHITE, 22);
        return;
    }
    box(s, x, y, Wide, High, 3, c);
    for (int i = 0; i < 6; i++)
        box(s, x + 6 + 8 * i, y + 6, 4, High - 12, 1, ribs);
}
/* A stack of them. When it did not work, some are missing. */
static void stack(gfx_surface_t *s, mood_t mood)
{
    enum { Green = 0x3f8f70, Violet = 0x7f63bd };
    unsigned green = lit(GREEN, mood), violet = lit(PURPLE, mood);
    container(s, 150, 101, green, lit(Green, mood), true);
    container(s, 208, 101, violet, lit(Violet, mood), true);
    container(s, 171, 66, violet, lit(Violet, mood), mood == WHOLE);
    container(s, 229, 66, green, lit(Green, mood), mood == WHOLE);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    docker_t *a = app;
    hosts_t *h = &a->h;
    if (h->screen == HOSTS)
        hosts_view(h, s, now, "Docker", stack);
    if (only_host(h))
        open_host(a);
    if (h->screen != HOSTS) {
        if (h->status == OS_PENDING)
            finish(a);
        bool quiet = unsaid(&a->vacancy.wait, h->status, now);
        clear(s, BG);
        if (h->screen == HOME) {
            L(12, 23, hostname_of(h), Title, WHITE);
            const words_t none = {T(EMPTY), T(EMPTY_HINT), T(AGAIN)};
            if (!a->count && !vacant(s, &a->vacancy, h->status, now, none, none, stack))
                host_places(s);
            int start = first_row(a->selected, a->count, 4);
            for (int i = start; i < start + 4 && i < a->count; i++) {
                char **row = a->rows + i * 4;
                bool on = !strcmp(row[2], "running");
                host_line(s, i - start, row[1],
                          on                          ? T(RUNNING)
                          : !strcmp(row[2], "paused") ? T(PAUSED)
                                                      : T(STOPPED),
                          on ? GREEN : MUTED, i == a->selected);
            }
        } else if (h->screen == LOGS) {
            L(12, 18, entry(a, 1), SmallB, GREEN);
            a->more = paragraph(s, a->reply, 39, 5, a->scroll, Mono, WHITE, false);
            if (!*a->reply) {
                stack(s, WHOLE);
                say(s, (words_t){T(NO_LOGS), T(NO_LOGS_HINT), NULL});
            }
        } else if (h->screen == CONFIRM) {
            L(12, 25, action_name(a, a->action), Title, 0xffb98a);
            L(12, 56, entry(a, 1), Medium, WHITE);
            L(12, 101, T(CONFIRM), SmallB, WHITE);
            L(12, 122, T(CANCEL), Caption, MUTED);
        } else {
            L(12, 22, entry(a, 1), Medium, WHITE);
            for (int i = 0; i < 3; i++)
                host_line(s, i, action_name(a, i), "", MUTED, i == a->action);
            L(12, 126, entry(a, 3), Caption, MUTED);
        }
        if (h->status && !quiet && (a->count || h->screen != HOME))
            toast(s, reason(h->status));
    }
    const vacancy_t *v = h->screen == HOSTS ? &h->vacancy : &a->vacancy;
    return h->status == OS_PENDING ? look_again(&v->wait, now, 120000) : OS_NEVER;
}
const os_app_t app_docker = {SUMIOS_API, sizeof(docker_t), open_app, close_app, key, draw};
