/* Non-interactive SSH. The host checks known_hosts and authenticates outside the device. */
#include "../common/hosts.h"
typedef struct {
    hosts_t h;
    char output[8192], command[385], history[5][385], saved[385];
    int scroll, used, entry;
    bool more;
} shell_t;
static void open_app(void *app, int64_t now)
{
    (void)now;
    list_hosts(&((shell_t *)app)->h);
}
static void close_app(void *app)
{
    os_cancel();
    erase(app, sizeof(shell_t));
}
static void submit(shell_t *a)
{
    if (!*a->command)
        return;
    a->h.status = host_request(&a->h, "exec", a->command, sizeof a->output);
    if (a->h.status == OS_PENDING) {
        if (a->used < 5)
            a->used++;
        memmove(a->history[1], a->history[0], (size_t)(a->used - 1) * sizeof a->history[0]);
        strcpy(a->history[0], a->command);
        a->entry = 0;
    }
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    shell_t *a = app;
    hosts_t *h = &a->h;
    if (k->kind == OS_RELEASE)
        return true;
    int c = k->code;
    if (h->status == OS_PENDING) {
        if (c == OS_KEY_ESC) {
            os_cancel();
            h->status = 0;
        }
        return true;
    }
    h->status = 0;
    if (h->screen == HOSTS) {
        if (!hosts_key(h, lower(c)))
            return false;
        if (h->screen == HOME)
            os_typing(true);
    } else if (c == OS_KEY_ESC) {
        erase(a->history, sizeof a->history);
        erase(a->output, sizeof a->output);
        erase(a->command, sizeof a->command);
        erase(a->saved, sizeof a->saved);
        os_typing(false);
        a->used = a->entry = a->scroll = 0;
        h->screen = HOSTS;
    } else if (c == OS_KEY_ENTER && k->kind == OS_PRESS)
        submit(a);
    else if (c == OS_KEY_UP || c == OS_KEY_DOWN) {
        if (!a->entry)
            strcpy(a->saved, a->command);
        a->entry = step(a->entry, -arrow(c), a->used + 1);
        strcpy(a->command, a->entry ? a->history[a->entry - 1] : a->saved);
    } else if (c == OS_KEY_LEFT && a->scroll)
        a->scroll--;
    else if (c == OS_KEY_RIGHT && a->more)
        a->scroll++;
    else
        edit(a->command, sizeof a->command, k, false);
    return true;
}
/* A terminal window that waits for a command. When it did not work, the cursor is hollow. */
static void window(gfx_surface_t *s, mood_t mood)
{
    unsigned green = lit(GREEN, mood);
    box(s, 152, 60, 100, 90, 8, lit(0x59636f, mood));
    box(s, 154, 62, 96, 86, 6, CARD);
    box(s, 154, 62, 96, 12, 6, lit(0x3a434d, mood));
    fill(s, 154, 69, 86, 5, lit(0x3a434d, mood));
    /* The prompt, larger than any font has it. */
    enum { X = 172, Y = 105, R = 6 };
    gfx_arc(s, FX(X), FX(Y - R), FX(R), FX(4), 14000, -46000, ink(green));
    gfx_arc(s, FX(X), FX(Y + R), FX(R), FX(4), 65536 * 3 / 4 - 2400, -46000, ink(green));
    line(s, X, Y - 17, X, Y + 17, 3, green);
    box(s, 188, Y - 14, 17, 28, 2, green);
    if (mood != WHOLE)
        box(s, 190, Y - 12, 13, 24, 1, CARD);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    shell_t *a = app;
    hosts_t *h = &a->h;
    if (h->screen == HOSTS)
        hosts_view(h, s, now, "SSH", window);
    else {
        if (h->status == OS_PENDING) {
            int n = answer(a->output, sizeof a->output);
            h->status = n < 0 ? n : 0;
            if (n >= 0) {
                a->command[0] = 0;
                a->scroll = 0;
                if (!n)
                    copy_text(a->output, sizeof a->output, T(DONE));
            }
        }
        /* What the last command said stays until there is something to say. */
        bool quiet = unsaid(&h->vacancy.wait, h->status, now);
        clear(s, BG);
        fit(12, 17, hostname_of(h), CaptionB, GREEN, 163);
        R(228, 17, "SSH", Caption, MUTED);
        if (h->status && !quiet) {
            const words_t w = trouble(h->status);
            L(12, 42, w.title, Small, h->status == OS_PENDING ? MUTED : 0xff9f86);
            if (w.hint)
                wrapped(s, 12, 61, w.hint, Small, MUTED, 216, 2, 17);
        } else if (!*a->output)
            L(12, 95, T(ENTER), Small, MUTED);
        else
            a->more = paragraph(s, a->output, 37, 4, a->scroll, Mono, WHITE, false);
        L(12, 123, "$", Mono, GREEN);
        const char *p = a->command;
        while (width(p, Mono) > 192)
            p = next_char(p);
        int x = L(29, 123, p, Mono, WHITE);
        if (h->status != OS_PENDING)
            fill(s, x + 29, 110, 7, 16, GREEN);
    }
    return h->status == OS_PENDING ? look_again(&h->vacancy.wait, now, 100000) : OS_NEVER;
}
const os_app_t app_ssh = {SUMIOS_API, sizeof(shell_t), open_app, close_app, key, draw};
