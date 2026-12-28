#pragma once
#include "vacant.h"
enum {
    HOSTS,
    HOME,
    BG = 0x08090a,
    MUTED = 0xb3b6be,
    GREEN = 0x7adbb1,
    PURPLE = 0xc4aaff,
    CARD = 0x14171a,
    FOCUS = 0x292f36
};
typedef struct {
    int screen, total, host, status;
    bool listed, only; /* The first list had one host, which opens by itself. */
    vacancy_t vacancy;
    char data[1024], *profiles[16];
} hosts_t;
static inline const char *hostname_of(hosts_t *h)
{
    return h->total ? h->profiles[h->host * 2] : "";
}
static inline void list_hosts(hosts_t *h)
{
    h->screen = HOSTS;
    h->status = ask("hosts", "", sizeof h->data);
}
static inline void host_line(gfx_surface_t *s, int i, const char *name, const char *value,
                             unsigned colour, bool on)
{
    int y = 32 + i * 25;
    box(s, on ? 4 : 8, y, on ? 232 : 224, 24, 8, on ? WHITE : CARD);
    int w = label(s, 222, y + 17, value, CaptionB, on ? 0x383c46 : colour, GFX_RIGHT, 86);
    fit(15, y + 17, name, on ? RowB : Row, on ? BG : WHITE, 199 - w);
}
/* The places of the rows of host_line before there is a list. */
static inline void host_places(gfx_surface_t *s)
{
    for (int i = 0; i < 4; i++)
        faint(s, 8, 32 + i * 25, 224, 24, 8, WHITE, 16);
}
static inline void hosts_view(hosts_t *h, gfx_surface_t *s, int64_t now, const char *app,
                              scene_t *scene)
{
    if (h->status == OS_PENDING) {
        int n = answer(h->data, sizeof h->data);
        h->status = n < 0 ? n : 0;
        if (n >= 0) {
            int count = records(h->data, 2, 8);
            h->total = count < 0 ? 0 : count;
            if (count < 0)
                h->status = OS_FAILED_REQUEST;
            split(h->data, h->profiles, h->total, 2);
            if (h->host >= h->total)
                h->host = 0;
            h->only = !h->listed && h->total == 1;
            h->listed = true;
            h->vacancy.known = count >= 0;
        }
    }
    clear(s, BG);
    L(12, 24, app, Title, WHITE);
    R(228, 24, T(HOSTS), Caption, PURPLE);
    if (!h->total) {
        const words_t none = {T(NEEDS_SETUP), T(SETUP_HINT), T(AGAIN)};
        if (!vacant(s, &h->vacancy, h->status, now, none, none, scene))
            host_places(s);
        return;
    }
    int start = first_row(h->host, h->total, 4);
    for (int i = start; i < h->total && i < start + 4; i++)
        host_line(s, i - start, h->profiles[2 * i], h->profiles[2 * i + 1], MUTED, h->host == i);
    if (!unsaid(&h->vacancy.wait, h->status, now) && h->status)
        toast(s, reason(h->status));
}
/* After hosts_view: true once, for the only host. */
static inline bool only_host(hosts_t *h)
{
    bool only = h->only;
    h->only = false;
    if (only)
        h->screen = HOME;
    return only;
}
static inline bool hosts_key(hosts_t *h, int c)
{
    if (arrow(c))
        h->host = step(h->host, arrow(c), h->total);
    else if (c == 'r' || (c == OS_KEY_ENTER && !h->total))
        list_hosts(h);
    else if (c == OS_KEY_ENTER) {
        h->screen = HOME;
        h->status = 0;
    } else
        return false;
    return true;
}
static inline int host_request(hosts_t *h, const char *action, const char *input, size_t cap)
{
    char request[768];
    int n = snprintf(request, sizeof request, "%d\n%s", h->host, input);
    return n < 0 || (size_t)n >= sizeof request ? OS_TOO_LARGE : ask(action, request, cap);
}
