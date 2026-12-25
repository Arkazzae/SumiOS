/* Inbox and one local draft. Only an explicit confirmation can submit it. */
#include "../common/service.h"
#include <math.h>

enum { Text = 0x1f1f1f, Faint = 0x494e54, Blue = 0x0b57d0, Rule = 0xdce1e6, Purple = 0x834abe };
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
static void inbox(mail_t *a, gfx_surface_t *s)
{
    if (!a->count) {
        message(s, WHITE, Text, a->status ? reason(a->status) : T(EMPTY),
                a->status == OS_PENDING ? "" : T(AGAIN));
        return;
    }
    int start = first_row(a->selected, a->count, 3);
    for (int i = 0; i < 3 && i + start < a->count; i++) {
        char **row = a->fields + COLUMNS * (i + start);
        int y = i == 0 ? 24 : i == 1 ? 67 : 111;
        bool selected = i + start == a->selected, unread = strchr(row[FLAGS], 'u') != NULL,
             marked = strchr(row[FLAGS], '*') != NULL;
        if (selected)
            box(s, 4, y - 21, 232, 42, 11, 0xc2e7ff);
        else if (i && i + start - 1 != a->selected)
            fill(s, 48, y - 22, 180, 1, Rule);
        avatar(s, row[SENDER], start + i, 26, y, 14);
        fit(49, y - 2, row[SENDER], unread ? RowB : Row, Text, 123);
        label(s, 228, y - 3, row[TIME], unread ? CaptionB : Caption, selected ? 0x064c98 : Faint,
              GFX_RIGHT, 50);
        fit(49, y + 14, row[SUBJECT], unread ? SmallB : Small, unread ? Text : Faint,
            marked ? 156 : 179);
        if (marked)
            star(s, 220, y + 10);
    }
}
static void read_mail(mail_t *a, gfx_surface_t *s)
{
    L(12, 24, item(a, SUBJECT), Title, Text);
    avatar(s, item(a, SENDER), a->selected, 25, 49, 13);
    fit(46, 47, item(a, SENDER), RowB, Text, 124);
    L(46, 61, T(SELF), Caption, Faint);
    label(s, 228, 47, item(a, TIME), Caption, Faint, GFX_RIGHT, 51);
    a->more = paragraph(s, a->body, 84, 3, a->scroll, Row, Text, false);
}
static void write_mail(mail_t *a, gfx_surface_t *s)
{
    draft_t *d = &a->draft;
    if (a->field == 0) {
        int x = 20 + L(12, 23, T(TO), SmallB, Blue);
        if (x < 44)
            x = 44;
        field(s, x, 23, d->to, 228 - x, Text, true);
    } else {
        line(s, 23, 11, 17, 17, 2, Blue);
        line(s, 17, 17, 23, 23, 2, Blue);
        line(s, 17, 17, 23, 17, 2, Blue);
        line(s, 23, 17, 28, 21, 2, Blue);
        int room = 183 - label(s, 228, 22, T(SEND), CaptionB, Blue, GFX_RIGHT, 130);
        fit(37, 23, *d->recipient ? d->recipient : d->to, RowB, Text, room < 86 ? room : 86);
    }
    fill(s, 12, 33, 216, 1, Rule);
    if (a->field == 1)
        field(s, 12, 53, d->subject, 216, Text, true);
    else
        L(12, 53, d->subject[0] ? d->subject : T(SUBJECT), Small, Faint);
    fill(s, 12, 63, 216, 1, Rule);
    paragraph(s, d->body, 86, 3, -1, Row, Text, a->field == 2);
}
static int64_t draw(void *app, gfx_surface_t *s, int64_t now)
{
    mail_t *a = app;
    if (a->status == OS_PENDING)
        finish(a);
    clear(s, WHITE);
    if (a->screen == INBOX)
        inbox(a, s);
    else if (a->screen == READ)
        read_mail(a, s);
    else if (a->screen == WRITE)
        write_mail(a, s);
    else
        message(s, WHITE, Text, a->screen == SEND ? T(CONFIRM) : T(DISCARD), T(CANCEL));
    if (a->note)
        toast(s, a->note);
    else if (a->status && (a->count || a->screen != INBOX))
        toast(s, reason(a->status));
    return a->status == OS_PENDING ? now + 120000 : OS_NEVER;
}
const os_app_t app_mail = {SUMIOS_API, sizeof(mail_t), open_app, close_app, key, draw};
