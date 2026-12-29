#include "inbox/inbox.h"

#include <string.h>

enum { VERSION = 1, IN_RECORD = INBOX_MAX / INBOX_RECORDS, HEAD = 9 };

/* A record holds its version and eight entries, each with two numbers and three texts. */
_Static_assert(1 + IN_RECORD * (HEAD + INBOX_ID + 2 * INBOX_TEXT) <= INBOX_RECORD, "a record fits");

static bool is(const inbox_entry_t *e, const char *app)
{
    return !strncmp(e->app, app, INBOX_ID);
}

static void set_id(char to[INBOX_ID], const char *id)
{
    size_t n = strnlen(id, INBOX_ID - 1);
    memset(to, 0, INBOX_ID);
    memcpy(to, id, n);
}

/* At most 47 bytes, whole characters, on one line. The rest of `to` is zero. */
static void set_text(char to[INBOX_TEXT], const char *text)
{
    size_t n = text ? strnlen(text, INBOX_TEXT) : 0;
    if (n == INBOX_TEXT)
        for (n--; n && ((uint8_t)text[n] & 0xC0) == 0x80; n--) {}
    memset(to, 0, INBOX_TEXT);
    for (size_t i = 0; i < n; i++)
        to[i] = (uint8_t)text[i] < ' ' || text[i] == 0x7F ? ' ' : text[i];
}

static bool blank(const char *text)
{
    while (*text == ' ')
        text++;
    return !*text;
}

static void take_out(inbox_entry_t *list, uint8_t *n, int i)
{
    memmove(&list[i], &list[i + 1], (size_t)(*n - i - 1) * sizeof *list);
    memset(&list[--*n], 0, sizeof *list);
}

static int count(const inbox_entry_t *list, int n, const char *app)
{
    int of = 0;
    for (int i = 0; i < n; i++)
        of += is(&list[i], app);
    return of;
}

/* The oldest read one, of `app` or of all with NULL, or the oldest when none was read. */
static int oldest(const inbox_t *in, const char *app)
{
    int last = -1;
    for (int i = in->come_n - 1; i >= 0; i--) {
        if (app && !is(&in->come[i], app))
            continue;
        if (!(in->come[i].flags & INBOX_UNREAD))
            return i;
        if (last < 0)
            last = i;
    }
    return last;
}

/* Puts `e` first in the list. It may lie in `waiting`, never in `come`. */
static void arrive(inbox_t *in, const inbox_entry_t *e, uint8_t flags)
{
    if (count(in->come, in->come_n, e->app) >= INBOX_PER_APP)
        inbox_remove(in, oldest(in, e->app));
    if (in->come_n == INBOX_MAX)
        inbox_remove(in, oldest(in, NULL));
    memmove(&in->come[1], &in->come[0], in->come_n * sizeof *e);
    in->come_n++;
    in->come[0] = *e;
    in->come[0].flags = flags;
    in->come[0].serial = ++in->serial;
}

static void wait_out(inbox_t *in, int i)
{
    take_out(in->waiting, &in->waiting_n, i);
    in->keep |= INBOX_KEEP_WAITING;
}

/* After those with the same time, so that they come in the order they were posted. */
static void wait_in(inbox_t *in, const inbox_entry_t *e)
{
    int i = in->waiting_n++;
    for (; i && in->waiting[i - 1].at > e->at; i--)
        in->waiting[i] = in->waiting[i - 1];
    in->waiting[i] = *e;
}

static inbox_entry_t entry(const char *app, uint16_t tag, const char *title, const char *line,
                           uint32_t at)
{
    inbox_entry_t e = {.at = at, .tag = tag};
    set_id(e.app, app);
    set_text(e.title, title);
    set_text(e.line, line);
    return e;
}

/* The waiting one of `app` with `tag`, or -1. */
static int waiting(const inbox_t *in, const char *app, uint16_t tag)
{
    for (int i = 0; tag && i < in->waiting_n; i++)
        if (in->waiting[i].tag == tag && is(&in->waiting[i], app))
            return i;
    return -1;
}

inbox_result_t inbox_post(inbox_t *in, const char *app, uint16_t tag, const char *title,
                          const char *line, int64_t at, uint32_t now)
{
    if (at < 0 || at > UINT32_MAX || (at && !now) || inbox_is_muted(in, app))
        return INBOX_REFUSED;
    inbox_entry_t e = entry(app, tag, title, line, at ? (uint32_t)at : now);
    if (blank(e.title))
        return INBOX_REFUSED;
    int before = waiting(in, app, tag);
    if (at > now) {
        if (before >= 0 && in->waiting[before].at == e.at &&
            !strcmp(in->waiting[before].title, e.title) && !strcmp(in->waiting[before].line, e.line))
            return INBOX_SAME;
        if (before < 0 && (in->waiting_n == INBOX_MAX ||
                           count(in->waiting, in->waiting_n, app) >= INBOX_PER_APP))
            return INBOX_REFUSED;
    }
    if (tag)
        inbox_cancel(in, app, tag);
    if (at > now) {
        wait_in(in, &e);
        in->keep |= INBOX_KEEP_WAITING;
        return INBOX_WAITS;
    }
    arrive(in, &e, INBOX_UNREAD);
    return INBOX_CAME;
}

void inbox_alarm(inbox_t *in, const char *app, const char *title, const char *line, uint32_t now)
{
    inbox_entry_t e = entry(app, 0, title, line, now);
    arrive(in, &e, INBOX_UNREAD | INBOX_ALARM);
}

void inbox_alarm_done(inbox_t *in, const char *app)
{
    for (int i = 0; i < in->come_n; i++)
        if (in->come[i].flags & INBOX_ALARM && is(&in->come[i], app))
            in->come[i].flags &= (uint8_t)~INBOX_UNREAD;
}

/* Whether `app` may show a banner now. Takes its turn when it may. */
static bool may_be_loud(inbox_t *in, const char *app, uint32_t up)
{
    if (!*app)
        return true;
    int place = 0;
    for (int i = 0; i < (int)(sizeof in->loud / sizeof *in->loud); i++) {
        if (!strncmp(in->loud[i].app, app, INBOX_ID)) {
            if (up - in->loud[i].up < INBOX_QUIET_S)
                return false;
            place = i;
            break;
        }
        if (!in->loud[i].app[0] || (in->loud[place].app[0] && in->loud[i].up < in->loud[place].up))
            place = i;
    }
    set_id(in->loud[place].app, app);
    in->loud[place].up = up;
    return true;
}

int inbox_due(inbox_t *in, uint32_t now, uint32_t up, bool *loud)
{
    int came = 0;
    *loud = false;
    while (now && in->waiting_n && in->waiting[0].at <= now) {
        if (!inbox_is_muted(in, in->waiting[0].app)) {
            *loud |= may_be_loud(in, in->waiting[0].app, up);
            arrive(in, &in->waiting[0], INBOX_UNREAD);
            came++;
        }
        wait_out(in, 0);
    }
    return came;
}

void inbox_cancel(inbox_t *in, const char *app, uint16_t tag)
{
    for (int i = in->waiting_n - 1; i >= 0; i--)
        if (is(&in->waiting[i], app) && (!tag || in->waiting[i].tag == tag))
            wait_out(in, i);
    for (int i = in->come_n - 1; i >= 0; i--)
        if (is(&in->come[i], app) && !(in->come[i].flags & INBOX_ALARM) &&
            (!tag || in->come[i].tag == tag))
            inbox_remove(in, i);
}

void inbox_forget(inbox_t *in, const char *app)
{
    inbox_cancel(in, app, 0);
    for (int i = in->come_n - 1; i >= 0; i--)
        if (is(&in->come[i], app))
            inbox_remove(in, i);
    inbox_unmute(in, app);
}

void inbox_remove(inbox_t *in, int come)
{
    if (come >= 0 && come < in->come_n)
        take_out(in->come, &in->come_n, come);
}

void inbox_clear(inbox_t *in)
{
    memset(in->come, 0, sizeof in->come);
    in->come_n = 0;
}

int inbox_unread(const inbox_t *in)
{
    int n = 0;
    for (int i = 0; i < in->come_n; i++)
        n += in->come[i].flags & INBOX_UNREAD;
    return n;
}

bool inbox_seen(inbox_t *in)
{
    bool any = false;
    for (int i = 0; i < in->come_n; i++)
        if (in->come[i].flags & INBOX_UNREAD) {
            in->come[i].flags = (uint8_t)((in->come[i].flags & ~INBOX_UNREAD) | INBOX_FRESH);
            any = true;
        }
    return any;
}

void inbox_left(inbox_t *in)
{
    for (int i = 0; i < in->come_n; i++)
        in->come[i].flags &= (uint8_t)~INBOX_FRESH;
}

static int muted(const inbox_t *in, const char *app)
{
    for (int i = 0; *app && i < in->muted_n; i++)
        if (!strncmp(in->muted[i], app, INBOX_ID))
            return i;
    return -1;
}

bool inbox_is_muted(const inbox_t *in, const char *app)
{
    return muted(in, app) >= 0;
}

bool inbox_mute(inbox_t *in, const char *app)
{
    if (!*app || inbox_is_muted(in, app))
        return *app;
    if (in->muted_n == INBOX_MUTED)
        return false;
    set_id(in->muted[in->muted_n++], app);
    in->keep |= INBOX_KEEP_SWITCHES;
    return true;
}

void inbox_unmute(inbox_t *in, const char *app)
{
    int i = muted(in, app);
    if (i < 0)
        return;
    memmove(in->muted[i], in->muted[i + 1], (size_t)(in->muted_n - i - 1) * INBOX_ID);
    memset(in->muted[--in->muted_n], 0, INBOX_ID);
    in->keep |= INBOX_KEEP_SWITCHES;
}

void inbox_set(inbox_t *in, bool quiet, bool silent)
{
    if (in->quiet == quiet && in->silent == silent)
        return;
    in->quiet = quiet;
    in->silent = silent;
    in->keep |= INBOX_KEEP_SWITCHES;
}

/* An entry in a record: when, the tag, the lengths of the id, title and line, and their bytes. */
size_t inbox_pack_waiting(const inbox_t *in, int record, uint8_t to[INBOX_RECORD])
{
    size_t size = 1;
    to[0] = VERSION;
    for (int i = record * IN_RECORD; i < in->waiting_n && i < (record + 1) * IN_RECORD; i++) {
        const inbox_entry_t *e = &in->waiting[i];
        const char *text[] = {e->app, e->title, e->line};
        uint8_t *head = &to[size];
        for (int b = 0; b < 4; b++)
            head[b] = (uint8_t)(e->at >> 8 * b);
        head[4] = (uint8_t)e->tag;
        head[5] = (uint8_t)(e->tag >> 8);
        size += HEAD;
        for (int t = 0; t < 3; t++) {
            size_t n = strlen(text[t]);
            head[6 + t] = (uint8_t)n;
            memcpy(&to[size], text[t], n);
            size += n;
        }
    }
    return size > 1 ? size : 0;
}

bool inbox_read_waiting(inbox_t *in, const uint8_t *from, size_t size)
{
    /* First all of it is checked, then it is taken. */
    for (int take = 0; take < 2; take++) {
        size_t at = 1;
        int n = 0;
        if (size < 1 + HEAD || size > INBOX_RECORD || from[0] != VERSION)
            return false;
        for (; at < size; n++) {
            const uint8_t *head = &from[at];
            if (size - at < HEAD || n == IN_RECORD)
                return false;
            size_t a = head[6], b = head[7], c = head[8];
            at += HEAD;
            if (a >= INBOX_ID || !b || b >= INBOX_TEXT || c >= INBOX_TEXT || size - at < a + b + c ||
                memchr(&from[at], 0, a + b + c))
                return false;
            if (take && in->waiting_n < INBOX_MAX) {
                inbox_entry_t e = {
                    .at = head[0] | (uint32_t)head[1] << 8 | (uint32_t)head[2] << 16 | (uint32_t)head[3] << 24,
                    .tag = (uint16_t)(head[4] | head[5] << 8)};
                memcpy(e.app, &from[at], a);
                memcpy(e.title, &from[at + a], b);
                memcpy(e.line, &from[at + a + b], c);
                wait_in(in, &e);
            }
            at += a + b + c;
        }
    }
    return true;
}

/* The version, the two switches, and the ids of the muted apps, 16 bytes each. */
size_t inbox_pack_switches(const inbox_t *in, uint8_t to[INBOX_RECORD])
{
    if (!in->quiet && !in->silent && !in->muted_n)
        return 0;
    to[0] = VERSION;
    to[1] = (uint8_t)(in->quiet | in->silent << 1);
    memcpy(&to[2], in->muted, (size_t)in->muted_n * INBOX_ID);
    return 2 + (size_t)in->muted_n * INBOX_ID;
}

bool inbox_read_switches(inbox_t *in, const uint8_t *from, size_t size)
{
    size_t n = size < 2 ? 0 : (size - 2) / INBOX_ID;
    if (size != 2 + n * INBOX_ID || n > INBOX_MUTED || from[0] != VERSION || from[1] > 3)
        return false;
    for (size_t i = 0; i < n; i++)
        if (!from[2 + i * INBOX_ID] || from[2 + (i + 1) * INBOX_ID - 1])
            return false;
    in->quiet = from[1] & 1;
    in->silent = from[1] & 2;
    memset(in->muted, 0, sizeof in->muted);
    memcpy(in->muted, &from[2], n * INBOX_ID);
    in->muted_n = (uint8_t)n;
    return true;
}
