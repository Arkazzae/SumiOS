#include "inbox/inbox.h"

#include <string.h>

enum { VERSION = 1, HALVES = INBOX_SWITCHES, IN_RECORD = INBOX_WAIT_MAX / HALVES, HEAD = 9 };

/* A record holds its version and up to eight entries, in no order. Each has when, the tag and the
 * lengths of the id, title and line in HEAD bytes, and then those three. */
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

/* Puts `e` first in the list. It does not lie in there. */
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

static size_t length(const uint8_t *head)
{
    return HEAD + (size_t)head[6] + head[7] + head[8];
}

static uint32_t when(const uint8_t *head)
{
    return head[0] | (uint32_t)head[1] << 8 | (uint32_t)head[2] << 16 | (uint32_t)head[3] << 24;
}

static uint16_t tag_of(const uint8_t *head)
{
    return (uint16_t)(head[4] | head[5] << 8);
}

static bool of_app(const uint8_t *head, const char *app)
{
    size_t n = strnlen(app, INBOX_ID - 1);
    return head[6] == n && !memcmp(head + HEAD, app, n);
}

/* Whether every byte of the record is as pack() makes it. */
static bool sound(const uint8_t *record, size_t size)
{
    if (size < 1 + HEAD || size > INBOX_RECORD || record[0] != VERSION)
        return false;
    int n = 0;
    for (size_t at = 1; at < size; at += length(&record[at]), n++) {
        const uint8_t *head = &record[at];
        if (size - at < HEAD || size - at < length(head) || head[6] >= INBOX_ID || !head[7] ||
            head[7] >= INBOX_TEXT || head[8] >= INBOX_TEXT || !when(head) ||
            memchr(head + HEAD, 0, length(head) - HEAD))
            return false;
    }
    return n <= IN_RECORD;
}

/* Entries start at 1. The size is 1 for a record without any. */
static size_t load(const inbox_t *in, int half, uint8_t record[INBOX_RECORD])
{
    size_t size = in->store ? in->store->load(half, record) : 0;
    record[0] = sound(record, size) ? VERSION : 0;
    if (record[0])
        return size;
    record[0] = VERSION;
    return 1;
}

static bool save(const inbox_t *in, int half, const uint8_t *record, size_t size)
{
    return in->store && in->store->save(half, record, size > 1 ? size : 0);
}

static size_t cut_out(uint8_t *record, size_t size, size_t at)
{
    size_t n = length(&record[at]);
    memmove(&record[at], &record[at + n], size - at - n);
    return size - n;
}

static size_t pack(uint8_t *record, size_t size, const inbox_entry_t *e)
{
    const char *text[] = {e->app, e->title, e->line};
    uint8_t *head = &record[size];
    for (int b = 0; b < 4; b++)
        head[b] = (uint8_t)(e->at >> 8 * b);
    head[4] = (uint8_t)e->tag;
    head[5] = (uint8_t)(e->tag >> 8);
    size += HEAD;
    for (int t = 0; t < 3; t++) {
        size_t n = strlen(text[t]);
        head[6 + t] = (uint8_t)n;
        memcpy(&record[size], text[t], n);
        size += n;
    }
    return size;
}

static void unpack(inbox_entry_t *e, const uint8_t *head)
{
    const uint8_t *text = head + HEAD;
    *e = (inbox_entry_t){.at = when(head), .tag = tag_of(head)};
    memcpy(e->app, text, head[6]);
    memcpy(e->title, text + head[6], head[7]);
    memcpy(e->line, text + head[6] + head[7], head[8]);
}

/* The one that comes as number `i` and its record, or -1. */
static int find(const inbox_t *in, int i, inbox_entry_t *out, size_t *place)
{
    struct {
        uint32_t at;
        uint16_t place;
        uint8_t half;
    } list[INBOX_WAIT_MAX];
    uint8_t record[INBOX_RECORD];
    int n = 0;
    for (int half = 0; half < HALVES; half++) {
        size_t size = load(in, half, record);
        for (size_t at = 1; at < size; at += length(&record[at])) {
            int k = n++;
            for (; k && list[k - 1].at > when(&record[at]); k--)
                list[k] = list[k - 1];
            list[k].at = when(&record[at]);
            list[k].place = (uint16_t)at;
            list[k].half = (uint8_t)half;
        }
    }
    if (i < 0 || i >= n)
        return -1;
    load(in, list[i].half, record);
    unpack(out, &record[list[i].place]);
    *place = list[i].place;
    return list[i].half;
}

bool inbox_waiting(const inbox_t *in, int i, inbox_entry_t *out)
{
    size_t place;
    return find(in, i, out, &place) >= 0;
}

static void look_ahead(inbox_t *in)
{
    inbox_entry_t e;
    in->next = inbox_waiting(in, 0, &e) ? e.at : 0;
}

/* Takes out those of `app` with `tag`, or all with 0. */
static void wait_out(inbox_t *in, const char *app, uint16_t tag)
{
    uint8_t record[INBOX_RECORD];
    if (!in->next)
        return;
    for (int half = 0; half < HALVES; half++) {
        size_t had = load(in, half, record), size = had;
        for (size_t at = 1; at < size;)
            if (of_app(&record[at], app) && (!tag || tag_of(&record[at]) == tag))
                size = cut_out(record, size, at);
            else
                at += length(&record[at]);
        if (size != had)
            save(in, half, record, size);
    }
}

/* In the place of the one with its tag, or in a free one. */
static inbox_result_t wait_in(inbox_t *in, const inbox_entry_t *e)
{
    uint8_t record[INBOX_RECORD];
    int half = -1, with = -1, of = 0;
    for (int h = 0; h < HALVES; h++) {
        int n = 0;
        size_t size = load(in, h, record);
        for (size_t at = 1; at < size; at += length(&record[at]), n++) {
            const uint8_t *head = &record[at];
            if (!of_app(head, e->app))
                continue;
            of++;
            if (!e->tag || tag_of(head) != e->tag)
                continue;
            with = h;
            inbox_entry_t was;
            unpack(&was, head);
            if (was.at == e->at && !strcmp(was.title, e->title) && !strcmp(was.line, e->line))
                return INBOX_SAME;
        }
        if (half < 0 && n < IN_RECORD)
            half = h;
    }
    if (with >= 0)
        half = with;
    else if (half < 0 || of >= INBOX_PER_APP)
        return INBOX_REFUSED;
    size_t size = load(in, half, record);
    for (size_t at = 1; with >= 0 && at < size; at += length(&record[at]))
        if (of_app(&record[at], e->app) && tag_of(&record[at]) == e->tag) {
            size = cut_out(record, size, at);
            break;
        }
    return save(in, half, record, pack(record, size, e)) ? INBOX_WAITS : INBOX_REFUSED;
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

static void take_back(inbox_t *in, const char *app, uint16_t tag)
{
    for (int i = in->come_n - 1; i >= 0; i--)
        if (is(&in->come[i], app) && !(in->come[i].flags & INBOX_ALARM) &&
            (!tag || in->come[i].tag == tag))
            inbox_remove(in, i);
}

inbox_result_t inbox_post(inbox_t *in, const char *app, uint16_t tag, const char *title,
                          const char *line, int64_t at, uint32_t now)
{
    if (at < 0 || at > UINT32_MAX || (at && !now) || inbox_is_muted(in, app))
        return INBOX_REFUSED;
    inbox_entry_t e = entry(app, tag, title, line, at ? (uint32_t)at : now);
    if (blank(e.title))
        return INBOX_REFUSED;
    if (at > now) {
        inbox_result_t result = wait_in(in, &e);
        if (result == INBOX_WAITS) {
            if (tag)
                take_back(in, app, tag);
            look_ahead(in);
        }
        return result;
    }
    if (tag)
        inbox_cancel(in, app, tag);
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

/* In a function of its own, so that its buffer and that of find() are never there together. */
static __attribute__((noinline)) bool drop(inbox_t *in, int half, size_t place)
{
    uint8_t record[INBOX_RECORD];
    size_t size = load(in, half, record);
    return save(in, half, record, cut_out(record, size, place));
}

int inbox_due(inbox_t *in, uint32_t now, uint32_t up, bool *loud)
{
    int came = 0;
    *loud = false;
    while (in->next && in->next <= now) {
        inbox_entry_t e;
        size_t place;
        int half = find(in, 0, &e, &place);
        if (half < 0 || !drop(in, half, place)) {
            in->next = 0; /* Or it would come again and again. */
            break;
        }
        if (!inbox_is_muted(in, e.app)) {
            *loud |= may_be_loud(in, e.app, up);
            arrive(in, &e, INBOX_UNREAD);
            came++;
        }
        look_ahead(in);
    }
    return came < INBOX_MAX ? came : INBOX_MAX; /* More can wait than the list holds. */
}

void inbox_cancel(inbox_t *in, const char *app, uint16_t tag)
{
    wait_out(in, app, tag);
    if (in->next)
        look_ahead(in);
    take_back(in, app, tag);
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

/* The version, the two switches, and the ids of the muted apps, 16 bytes each. */
enum { SWITCHES = 2 + INBOX_MUTED * INBOX_ID };

static void save_switches(inbox_t *in)
{
    uint8_t record[SWITCHES] = {VERSION, (uint8_t)(in->quiet | in->silent << 1)};
    size_t size = 2 + (size_t)in->muted_n * INBOX_ID;
    memcpy(&record[2], in->muted, size - 2);
    if (in->store)
        in->store->save(INBOX_SWITCHES, record, record[1] || in->muted_n ? size : 0);
}

static void load_switches(inbox_t *in)
{
    uint8_t record[INBOX_RECORD];
    size_t size = in->store->load(INBOX_SWITCHES, record), n = size < 2 ? 0 : (size - 2) / INBOX_ID;
    if (size != 2 + n * INBOX_ID || n > INBOX_MUTED || record[0] != VERSION || record[1] > 3)
        return;
    for (size_t i = 0; i < n; i++)
        if (!record[2 + i * INBOX_ID] || record[2 + (i + 1) * INBOX_ID - 1])
            return;
    in->quiet = record[1] & 1;
    in->silent = record[1] & 2;
    memcpy(in->muted, &record[2], n * INBOX_ID);
    in->muted_n = (uint8_t)n;
}

void inbox_start(inbox_t *in, const inbox_store_t *store)
{
    memset(in, 0, sizeof *in);
    in->store = store;
    if (store)
        load_switches(in);
    look_ahead(in);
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
    save_switches(in);
    return true;
}

void inbox_unmute(inbox_t *in, const char *app)
{
    int i = muted(in, app);
    if (i < 0)
        return;
    memmove(in->muted[i], in->muted[i + 1], (size_t)(in->muted_n - i - 1) * INBOX_ID);
    memset(in->muted[--in->muted_n], 0, INBOX_ID);
    save_switches(in);
}

void inbox_set(inbox_t *in, bool quiet, bool silent)
{
    if (in->quiet == quiet && in->silent == silent)
        return;
    in->quiet = quiet;
    in->silent = silent;
    save_switches(in);
}
