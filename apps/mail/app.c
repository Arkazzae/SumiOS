/* Inbox and one local draft. Only an explicit confirmation can submit it. */
#include "../common/list.h"
#include "../common/vacant.h"
#include <math.h>

enum { Blue = 0x86c5ff, Purple = 0x834abe };
enum { INBOX, READ, WRITE, SEND, DELETE_DRAFT };
enum { LIST, BODY, SUBMIT, STAR };
enum { SENDER, SUBJECT, TIME, FLAGS, ADDRESS, UID, COLUMNS };
typedef struct {
    unsigned char version;
    char to[112], subject[156], recipient[64], uid[48], body[640];
} draft_t;
typedef struct {
    draft_t draft;
    int count, selected, screen, operation, status, scroll, field, back;
    bool more, sending;
    const char *note;
    vacancy_t vacancy;
    char list[6144], body[6144], *fields[24 * COLUMNS];
} mail_t;
_Static_assert(sizeof(draft_t) <= 1024, "one draft slot");

static char *item(mail_t *a, int col)
{
    return a->fields[COLUMNS * a->selected + col];
}
static bool present(const draft_t *d)
{
    return d->to[0] || d->subject[0] || d->body[0];
}
static bool clean(const char *p, size_t n)
{
    size_t used = strnlen(p, n);
    return used < n && valid_utf8(p, used) && !strchr(p, '\t') && !strchr(p, '\r') &&
           !strchr(p, '\n');
}
static void forget(mail_t *a)
{
    os_forget("draft");
    memset(&a->draft, 0, sizeof a->draft);
}
static void remember(mail_t *a)
{
    if (!present(&a->draft)) {
        forget(a);
        return;
    }
    a->draft.version = 1;
    if (!os_save("draft", &a->draft, sizeof a->draft))
        a->note = T(STORAGE);
}
static void request(mail_t *a, int op, const char *action, const char *body)
{
    a->note = NULL;
    a->operation = op;
    a->status = ask(action, body, sizeof a->body);
}
static void open_app(void *app, int64_t now)
{
    (void)now;
    mail_t *a = app;
    draft_t *d = &a->draft;
    if (os_load("draft", d, sizeof *d) != sizeof *d || d->version != 1 ||
        !clean(d->to, sizeof d->to) || !clean(d->subject, sizeof d->subject) ||
        !clean(d->recipient, sizeof d->recipient) || !clean(d->uid, sizeof d->uid) ||
        !memchr(d->body, 0, sizeof d->body) || !valid_utf8(d->body, strlen(d->body)))
        memset(d, 0, sizeof *d);
    request(a, LIST, "list", "");
}
static void close_app(void *app)
{
    mail_t *a = app;
    os_cancel();
    if (a->screen >= WRITE)
        remember(a);
    erase(a, sizeof *a);
}
static void finish(mail_t *a)
{
    int n = answer(a->body, sizeof a->body);
    a->status = n < 0 ? n : 0;
    if (n < 0) {
        if (n != OS_PENDING && a->operation == SUBMIT) {
            a->note = T(UNCONFIRMED);
            a->sending = false;
        }
        return;
    }
    switch (a->operation) {
    case LIST: {
        int count = records(a->body, COLUMNS, 24);
        if (count < 0) {
            a->status = OS_FAILED_REQUEST;
            return;
        }
        memcpy(a->list, a->body, (size_t)n + 1);
        split(a->list, a->fields, count, COLUMNS);
        a->count = count;
        a->vacancy.known = true;
        if (a->selected >= count)
            a->selected = 0;
        if (present(&a->draft))
            a->note = T(DRAFT);
        break;
    }
    case BODY:
        a->screen = READ;
        a->scroll = 0;
        break;
    case SUBMIT:
        forget(a);
        a->screen = INBOX;
        os_typing(false);
        a->note = T(SENT);
        a->sending = false;
        break;
    case STAR:
        request(a, LIST, "list", "");
        break;
    }
}
static void compose(mail_t *a, bool reply)
{
    draft_t *d = &a->draft;
    if (reply && present(d) && strcmp(d->uid, item(a, UID))) {
        a->note = T(REPLACE);
        return;
    }
    if (reply && !present(d)) {
        if (strlen(item(a, ADDRESS)) >= sizeof d->to || strlen(item(a, UID)) >= sizeof d->uid) {
            a->note = T(LIMIT);
            return;
        }
        strcpy(d->to, item(a, ADDRESS));
        strcpy(d->uid, item(a, UID));
        copy_text(d->recipient, sizeof d->recipient, item(a, SENDER));
        copy_text(d->subject, sizeof d->subject, "Re: ");
        copy_text(d->subject + 4, sizeof d->subject - 4, item(a, SUBJECT));
    }
    a->back = a->screen;
    a->field = d->subject[0] ? 2 : d->to[0] ? 1 : 0;
    a->screen = WRITE;
    a->status = 0;
    os_typing(true);
}
static void write_key(mail_t *a, const os_key_t *k)
{
    draft_t *d = &a->draft;
    unsigned c = k->code;
    if (a->screen == SEND || a->screen == DELETE_DRAFT) {
        if (c == OS_KEY_ENTER && k->kind == OS_PRESS && !k->held) {
            if (a->screen == SEND) {
                char msg[1024];
                snprintf(msg, sizeof msg, "%s\t%s\t%s\n%s", d->to, d->subject, d->uid, d->body);
                a->screen = WRITE;
                request(a, SUBMIT, "send", msg);
                a->sending = a->status == OS_PENDING;
            } else {
                forget(a);
                a->screen = a->back;
                os_typing(false);
            }
        } else if (c == OS_KEY_ESC)
            a->screen = WRITE;
        return;
    }
    if (c == OS_KEY_ESC) {
        remember(a);
        os_typing(false);
        a->screen = a->back;
    } else if (c == OS_KEY_DELETE && (k->held & OS_CTRL))
        a->screen = DELETE_DRAFT;
    else if (c == OS_KEY_ENTER && (k->held & OS_CTRL)) {
        if (!strchr(d->to, '@') || !d->subject[0] || !d->body[0])
            a->note = T(INVALID);
        else {
            remember(a);
            a->screen = SEND;
        }
    } else if (c == OS_KEY_TAB || (c == OS_KEY_ENTER && a->field < 2))
        a->field = step(a->field, k->held & OS_SHIFT ? -1 : 1, 3);
    else if (a->field == 0) {
        if (edit(d->to, sizeof d->to, k, false))
            d->recipient[0] = d->uid[0] = 0;
    } else if (a->field == 1)
        edit(d->subject, sizeof d->subject, k, false);
    else
        edit(d->body, sizeof d->body, k, true);
}
static bool key(void *app, const os_key_t *k, int64_t now)
{
    (void)now;
    mail_t *a = app;
    if (k->kind == OS_RELEASE)
        return true;
    int c = lower(k->code);
    a->note = NULL;
    if (a->status == OS_PENDING) {
        if (c == OS_KEY_ESC && !a->sending) {
            os_cancel();
            a->status = 0;
        }
        return true;
    }
    a->status = 0;
    if (a->screen >= WRITE)
        write_key(a, k);
    else if (c == 'c')
        compose(a, false);
    else if (a->screen == READ) {
        if (c == OS_KEY_ESC)
            a->screen = INBOX;
        else if (c == 'r' || c == OS_KEY_ENTER)
            compose(a, true);
        else if (arrow(c) > 0 && a->more)
            a->scroll++;
        else if (arrow(c) < 0 && a->scroll)
            a->scroll--;
    } else if (c == 'r' || (c == OS_KEY_ENTER && !a->count))
        request(a, LIST, "list", "");
    else if (arrow(c))
        a->selected = step(a->selected, arrow(c), a->count);
    else if (c == OS_KEY_ENTER && a->count)
        request(a, BODY, "read", item(a, UID));
    else if (c == 's' && a->count) {
        char b[80];
        snprintf(b, sizeof b, "%s\t%d", item(a, UID), !strchr(item(a, FLAGS), '*'));
        request(a, STAR, "star", b);
    } else
        return false;
    return true;
}

static void avatar(gfx_surface_t *s, const char *name, int i, int x, int y, int r)
{
    const unsigned cols[] = {Purple, 0x08786c, 0xb44923, 0x1944aa, 0x9c306e};
    circle(s, x, y, r, cols[i % 5]);
    char initial[5] = {0};
    memcpy(initial, name, (size_t)(next_char(name) - name));
    C(x, y + 5, initial, RowB, WHITE);
}

static void star(gfx_surface_t *s, int x, int y)
{
    gfx_point_t p[10];
    for (int i = 0; i < 10; i++) {
        double r = (i % 2) ? 3.6 : 8, a = 0.62831853072 * i;
        p[i] = (gfx_point_t){FX(x + r * sin(a)), FX(y - r * cos(a))};
    }
    gfx_polygon(s, p, 10, ink(0xe99d00));
}
/* An envelope with a letter coming out. When nothing can come, it is closed. */
static void envelope(gfx_surface_t *s, mood_t mood)
{
    enum { Left = 152, Right = 236, Middle = 194, Shade = 0x55307d, Edge = 0xa06ed8 };
    unsigned paper = lit(Purple, mood), edge = lit(Edge, mood);
    if (mood == WHOLE) {
        tri(s, Left + 1, 94, Middle, 59, Right - 1, 94, Shade);
        box(s, Left, 91, Right - Left, 60, 5, Shade);
        box(s, 163, 70, 62, 60, 4, WHITE);
        box(s, 171, 79, 27, 5, 2, Purple);
        box(s, 171, 89, 46, 3, 1.5, 0xc4c4c4);
        box(s, 171, 96, 38, 3, 1.5, 0xc4c4c4);
        const gfx_point_t front[] = {{FX(Left), FX(97)},
                                     {FX(Middle), FX(123)},
                                     {FX(Right), FX(97)},
                                     {FX(Right), FX(149)},
                                     {FX(Left), FX(149)}};
        gfx_polygon(s, front, 5, ink(paper));
        line(s, Left + 1, 97, Middle, 123, 2, edge);
        line(s, Middle, 123, Right - 1, 97, 2, edge);
        return;
    }
    box(s, Left, 73, Right - Left, 70, 8, paper);
    line(s, Left + 4, 134, 182, 106, 2, lit(Shade, mood));
    line(s, Right - 4, 134, 206, 106, 2, lit(Shade, mood));
    line(s, Left + 4, 77, Middle, 113, 3, edge);
    line(s, Middle, 113, Right - 4, 77, 3, edge);
}
static void no_mail(mail_t *a, gfx_surface_t *s, int64_t now)
{
    words_t empty = {T(EMPTY), T(COMPOSE), T(AGAIN)};
    if (a->note)
        empty.hint = a->note;
    if (!vacant(s, &a->vacancy, a->status, now, empty,
                (words_t){T(NEEDS_SETUP), T(SETUP_HINT), T(AGAIN)}, envelope))
        list_places(s, 4, 40, 44, 3);
    else
        L(12, 23, T(MAIL), Title, WHITE);
}
static void inbox(mail_t *a, gfx_surface_t *s, int64_t now)
{
    if (!a->count) {
        no_mail(a, s, now);
        return;
    }
    int start = first_row(a->selected, a->count, 3);
    for (int i = 0; i < 3 && i + start < a->count; i++) {
        char **row = a->fields + COLUMNS * (i + start);
        int y = 24 + 44 * i;
        bool on = i + start == a->selected, unread = strchr(row[FLAGS], 'u') != NULL,
             marked = strchr(row[FLAGS], '*') != NULL;
        unsigned text = on ? Paper : WHITE, dim = on ? OnWhite : Dim;
        list_card(s, y - 20, 40, on);
        avatar(s, row[SENDER], start + i, 28, y, 14);
        if (unread) {
            circle(s, 39, y - 10, 5, on ? WHITE : Card);
            circle(s, 39, y - 10, 3.5, on ? 0x105cc8 : Blue);
        }
        int time = label(s, 224, y - 3, row[TIME], Caption, dim, GFX_RIGHT, 58);
        fit(50, y - 2, row[SENDER], unread || on ? RowB : Row, text, 168 - time);
        fit(50, y + 14, row[SUBJECT], Small, unread ? text : dim, marked ? 153 : 174);
        if (marked)
            star(s, 216, y + 9);
    }
}
static void read_mail(mail_t *a, gfx_surface_t *s)
{
    L(12, 24, item(a, SUBJECT), Title, WHITE);
    box(s, 8, 31, 224, 36, 9, Card);
    avatar(s, item(a, SENDER), a->selected, 27, 49, 13);
    fit(46, 47, item(a, SENDER), RowB, WHITE, 124);
    L(46, 61, T(SELF), Caption, Dim);
    label(s, 228, 47, item(a, TIME), Caption, Dim, GFX_RIGHT, 51);
    a->more = paragraph(s, a->body, 84, 3, a->scroll, Row, WHITE, false);
}
static void write_mail(mail_t *a, gfx_surface_t *s)
{
    draft_t *d = &a->draft;
    list_card(s, 4, 27, a->field == 0);
    list_card(s, 34, 27, a->field == 1);
    list_card(s, 64, 67, a->field == 2);
    if (a->field == 0) {
        int x = 20 + L(12, 23, T(TO), SmallB, OnWhite);
        if (x < 44)
            x = 44;
        field(s, x, 23, d->to, 228 - x, Paper, true);
    } else {
        line(s, 23, 11, 17, 17, 2, Blue);
        line(s, 17, 17, 23, 23, 2, Blue);
        line(s, 17, 17, 23, 17, 2, Blue);
        line(s, 23, 17, 28, 21, 2, Blue);
        int room = 183 - label(s, 228, 22, T(SEND), CaptionB, Blue, GFX_RIGHT, 130);
        fit(37, 23, *d->recipient ? d->recipient : d->to, RowB, WHITE, room);
    }
    if (a->field == 1)
        field(s, 12, 53, d->subject, 216, Paper, true);
    else
        L(12, 53, d->subject[0] ? d->subject : T(SUBJECT), Small, Dim);
    paragraph(s, d->body, 84, 3, -1, Row, a->field == 2 ? Paper : WHITE, a->field == 2);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    mail_t *a = app;
    if (a->status == OS_PENDING)
        finish(a);
    clear(s, Paper);
    if (a->screen == INBOX)
        inbox(a, s, now);
    else if (a->screen == READ)
        read_mail(a, s);
    else if (a->screen == WRITE)
        write_mail(a, s);
    else {
        box(s, 8, 23, 224, 89, 18, 0x333333);
        C(120, 61, a->screen == SEND ? T(CONFIRM) : T(DISCARD), Medium, WHITE);
        C(120, 86, T(CANCEL), Small, Dim);
    }
    bool quiet = unsaid(&a->vacancy.wait, a->status, now);
    if (a->screen == INBOX && !a->count)
        ; /* The screen says it. */
    else if (a->note)
        toast(s, a->note);
    else if (a->status && !quiet)
        toast(s, reason(a->status));
    return a->status == OS_PENDING ? look_again(&a->vacancy.wait, now, 120000) : OS_NEVER;
}
const os_app_t app_mail = {SUMIOS_API, sizeof(mail_t), open_app, close_app, key, draw};
