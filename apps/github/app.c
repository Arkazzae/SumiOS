/* Repository inbox. A response never supplies an endpoint or a credential. */
#include "../common/service.h"
enum {
    GH = 0x0d1117,
    GHTxt = 0xf0f6fc,
    GHMuted = 0x9ca7b4,
    GHEdge = 0x30363d,
    GHBlue = 0x58a6ff,
    Green = 0x3fca62,
    Violet = 0xbc8cff
};
enum { REPO, KIND, TITLE, REF, ID, USER, AGE, COLUMNS };
enum { INBOX, DETAIL, DIFF };
typedef struct {
    int selected, count, screen, status, scroll, requested;
    unsigned repo;
    bool more;
    char *fields[30 * COLUMNS], list[6144], body[8192];
} hub_t;

static char *entry(hub_t *h, int col)
{
    return h->fields[h->selected * COLUMNS + col];
}
static void request(hub_t *h, int screen)
{
    char request[96];
    if (screen == INBOX)
        snprintf(request, sizeof request, "%u", h->repo);
    else
        snprintf(request, sizeof request, "%u\t%s\t%s", h->repo, entry(h, KIND), entry(h, ID));
    h->requested = screen;
    h->status = ask(screen == INBOX  ? "list"
                    : screen == DIFF ? "diff"
                                     : "read",
                    request, screen == INBOX ? sizeof h->list : sizeof h->body);
}
static void open_app(void *app, int64_t now)
{
    (void)now;
    hub_t *h = app;
    os_load("repo", &h->repo, sizeof h->repo);
    request(h, INBOX);
}
static void close_app(void *app)
{
    hub_t *h = app;
    os_cancel();
    os_save("repo", &h->repo, sizeof h->repo);
    erase(h, sizeof *h);
}
static void finish(hub_t *h)
{
    int n = answer(h->body, sizeof h->body);
    h->status = n < 0 ? n : 0;
    if (n < 0)
        return;
    h->screen = h->requested;
    h->scroll = 0;
    if (h->screen == INBOX) {
        int count = records(h->body, COLUMNS, 30);
        if (count < 0 || n >= (int)sizeof h->list) {
            h->status = OS_FAILED_REQUEST;
            return;
        }
        memcpy(h->list, h->body, (size_t)n + 1);
        h->count = count;
        split(h->list, h->fields, count, COLUMNS);
        if (h->selected >= count)
            h->selected = 0;
    }
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    hub_t *h = app;
    if (k->kind == OS_RELEASE)
        return true;
    int c = lower(k->code);
    if (h->status == OS_PENDING) {
        if (c == OS_KEY_ESC) {
            os_cancel();
            h->status = 0;
        }
        return true;
    }
    h->status = 0;
    if (h->screen != INBOX) {
        if (c == OS_KEY_ESC)
            h->screen = INBOX;
        else if (arrow(c) > 0 && h->more)
            h->scroll++;
        else if (arrow(c) < 0 && h->scroll)
            h->scroll--;
        else if ((c == 'd' || c == OS_KEY_ENTER) && entry(h, KIND)[0] == 'p') {
            h->screen = INBOX;
            request(h, h->requested == DIFF ? DETAIL : DIFF);
        }
    } else if (c == OS_KEY_TAB) {
        h->repo++;
        h->count = h->selected = 0;
        request(h, INBOX);
    } else if (c == 'r' || (c == OS_KEY_ENTER && !h->count))
        request(h, INBOX);
    else if (arrow(c))
        h->selected = step(h->selected, arrow(c), h->count);
    else if ((c == OS_KEY_ENTER || c == 'd') && h->count)
        request(h, c == 'd' && entry(h, KIND)[0] == 'p' ? DIFF : DETAIL);
    else
        return false;
    return true;
}
static void badge(gfx_surface_t *s, char kind, int y)
{
    int x = 20;
    if (kind == 'p') {
        ring(s, x - 5, y - 5, 2, 1.8, Violet);
        ring(s, x - 5, y + 5, 2, 1.8, Violet);
        ring(s, x + 5, y + 5, 2, 1.8, Violet);
        line(s, x - 5, y - 2.5, x - 5, y + 2.5, 1.8, Violet);
        line(s, x + 5, y + 2.5, x + 5, y - 3, 1.8, Violet);
        line(s, x + 5, y - 3, x + 3, y - 5, 1.8, Violet);
        line(s, x + 3, y - 5, x, y - 5, 1.8, Violet);
        tri(s, x - 1, y - 5, x + 2.7, y - 8.5, x + 2.7, y - 1.5, Violet);
    } else if (kind == 'i') {
        ring(s, x, y, 6.6, 1.8, Green);
        circle(s, x, y, 2, Green);
    } else {
        ring(s, x, y, 6.7, 1.7, 0xf85149);
        line(s, x - 2, y - 2, x + 2, y + 2, 1.7, 0xf85149);
        line(s, x + 2, y - 2, x - 2, y + 2, 1.7, 0xf85149);
    }
}
static void inbox(hub_t *h, gfx_surface_t *s)
{
    if (!h->count) {
        message(s, GH, GHTxt, h->status ? reason(h->status) : T(EMPTY),
                h->status == OS_PENDING ? "" : T(AGAIN));
        return;
    }
    char owner[96];
    copy_text(owner, sizeof owner, entry(h, REPO));
    char *name = strchr(entry(h, REPO), '/');
    int x = 12;
    if (name && (size_t)(name - entry(h, REPO)) < sizeof owner) {
        owner[name - entry(h, REPO)] = 0;
        name++;
        size_t used = strlen(owner);
        if (used + 4 < sizeof owner)
            memcpy(owner + used, " / ", 4);
        x += fit(12, 23, owner, Small, GHMuted, 87);
    } else
        name = owner;
    fit(x, 23, name, Medium, GHTxt, 179 - x);
    R(228, 23, T(INBOX), SmallB, GHTxt);
    fill(s, 183, 30, 49, 2, 0xf78166);
    int start = first_row(h->selected, h->count, 3);
    for (int i = 0; i < 3 && start + i < h->count; i++) {
        int y = 50 + 34 * i;
        char **row = h->fields + (start + i) * COLUMNS;
        bool on = start + i == h->selected;
        fill(s, 0, y - (i ? 17 : 18), 240, 1, GHEdge);
        if (on) {
            fill(s, 0, y - 17, 240, 34, 0x1b2b40);
            fill(s, 0, y - 17, 3, 34, 0x368aff);
        }
        badge(s, *row[KIND], y);
        int right = label(s, 228, y + 5, row[REF], Small, on ? GHBlue : GHMuted, GFX_RIGHT, 70);
        fit(37, y + 5, row[TITLE], on ? RowB : Row, GHTxt, 184 - right);
    }
}
static const char *repo_name(hub_t *h)
{
    char *p = strchr(entry(h, REPO), '/');
    return p ? p + 1 : entry(h, REPO);
}
static void detail(hub_t *h, gfx_surface_t *s)
{
    char t[88], k = *entry(h, KIND);
    badge(s, k, 17);
    snprintf(t, sizeof t, "%s %s", k == 'i' ? T(ISSUE) : k == 'p' ? "PR" : T(TEST), entry(h, REF));
    fit(36, 22, t, SmallB, GHMuted, 102);
    label(s, 228, 22, repo_name(h), Small, GHBlue, GFX_RIGHT, 89);
    L(12, 47, entry(h, TITLE), Title, GHTxt);
    fill(s, 12, 57, 216, 1, GHEdge);
    fit(12, 76, entry(h, USER), SmallB, GHBlue, 125);
    label(s, 228, 76, entry(h, AGE), Caption, GHMuted, GFX_RIGHT, 86);
    h->more = paragraph(s, h->body, 98, 2, h->scroll, Row, GHTxt, false);
}
static void diff(hub_t *h, gfx_surface_t *s)
{
    badge(s, 'p', 17);
    fit(37, 22, entry(h, TITLE), RowB, GHTxt, 139);
    label(s, 228, 22, entry(h, REF), Small, GHMuted, GFX_RIGHT, 50);
    char summary[160];
    copy_text(summary, sizeof summary, h->body);
    summary[strcspn(summary, "\n")] = 0;
    char *fields = summary, *name = strsep(&fields, "\t"),
         *add = fields ? strsep(&fields, "\t") : NULL;
    fill(s, 0, 31, 240, 24, 0x181e26);
    fit(12, 48, name, Mono, GHTxt, 128);
    if (add && fields) {
        label(s, 205, 48, add, Mono, 0x68d391, GFX_RIGHT, 36);
        label(s, 229, 48, fields, Mono, 0xff8583, GFX_RIGHT, 23);
    }
    const char *p = strchr(h->body, '\n');
    h->more = false;
    if (!p)
        return;
    p++;
    for (int i = -h->scroll; *p && i < 4; i++) {
        size_t n = strcspn(p, "\n");
        if (n > 27)
            n = gfx_text_fit(os_font(Mono), p, n, 0, 216);
        if (i >= 0) {
            int y = 71 + 20 * i - (i == 3);
            unsigned fg = GHMuted;
            if (*p == '-' || *p == '+') {
                fill(s, 0, y - 15, 240, 20, *p == '-' ? 0x481d26 : 0x123522);
                fg = *p == '-' ? 0xffb3af : 0xacfac2;
            }
            gfx_style_t st = {os_font(Mono), GFX_LEFT, 0, ink(fg)};
            gfx_text(s, 12, y, p, n, &st);
        }
        p += n;
        if (*p == '\n')
            p++;
    }
    h->more = *p != 0;
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    hub_t *h = app;
    if (h->status == OS_PENDING)
        finish(h);
    clear(s, GH);
    if (h->screen == DETAIL)
        detail(h, s);
    else if (h->screen == DIFF)
        diff(h, s);
    else
        inbox(h, s);
    if (h->count && h->status)
        toast(s, reason(h->status));
    return h->status == OS_PENDING ? now + 120000 : OS_NEVER;
}
const os_app_t app_github = {SUMIOS_API, sizeof(hub_t), open_app, close_app, key, draw};
