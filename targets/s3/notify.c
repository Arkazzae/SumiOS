#include "notify.h"

#include <string.h>

#include "app.h"
#include "banner.h"
#include "card/apps.h"
#include "civil.h"
#include "gfx/assets.h"
#include "home.h"
#include "preferences.h"
#include "store.h"
#include "sumios/system.h"
#ifdef S3_CARD
#include "lock.h"
#include "pcm.h"
#include "voice.h"
#endif

static struct {
    inbox_t inbox;
    uint32_t library;    /* Its generation when the banner took an icon from it. */
    const uint8_t *icon; /* That icon, or NULL. */
    uint16_t say;        /* The entry of the system that waits for its banner, by its serial. */
    bool news;           /* The shell has not heard of the last change. It does once it is in front. */
    bool low, empty;     /* What was said about the battery. */
    uint8_t told;        /* How many unread ones the lock has on it. */
    char gone[INBOX_ID]; /* An app that was removed. The next step forgets it. */
} state;

static const struct {
    text_t title, line; /* One of them is 0 when the detail stands there. */
    const gfx_icon_t *icon;
    bool loud;
} kinds[S3_NOTIFY_KINDS] = {
    [S3_NOTIFY_BATTERY] = {TEXT_SAYS_BATTERY, TEXT_SAYS_BATTERY_LINE, &gfx_icon_battery, true},
    [S3_NOTIFY_EMPTY] = {TEXT_SAYS_EMPTY, TEXT_SAYS_EMPTY_LINE, &gfx_icon_battery, true},
    [S3_NOTIFY_STOPPED] = {0, TEXT_SAYS_STOPPED, &gfx_icon_settings, false},
};

/* While the lock is on, entries come in and only the alarm of a card is heard. */
static bool locked(void)
{
#ifdef S3_CARD
    return s3_locked();
#else
    return false;
#endif
}

/* Seconds since 1970 in UTC, 0 while the time is not known. */
static uint32_t seconds(void)
{
    int64_t utc = s3_wall_utc() / 1000000;
    return utc > 0 && utc <= UINT32_MAX ? (uint32_t)utc : 0;
}

/* The names of the inbox's records, under the id of the system. */
static const char *const names[INBOX_RECORDS] = {"notices-1", "notices-2", "notices"};

static size_t load(int record, uint8_t to[INBOX_RECORD])
{
    return s3_app_load(S3_SYSTEM_ID, names[record], to, INBOX_RECORD);
}

static bool save(int record, const uint8_t *from, size_t size)
{
    return s3_app_save(S3_SYSTEM_ID, names[record], from, size);
}

void s3_notify_start(void)
{
    static const inbox_store_t store = {load, save};
    memset(&state, 0, sizeof state);
    inbox_start(&state.inbox, &store);
}

inbox_t *s3_notify_inbox(void)
{
    return &state.inbox;
}

unsigned s3_notify_unread(void)
{
    return (unsigned)inbox_unread(&state.inbox);
}

/* Comes from a service, whose stack has no room for a record. */
void s3_notify_gone(const char *id)
{
    if (state.gone[0])
        inbox_forget(&state.inbox, state.gone);
    memset(state.gone, 0, sizeof state.gone);
    memcpy(state.gone, id, strnlen(id, sizeof state.gone - 1));
}

bool os_notify(const os_notice_t *notice)
{
    const char *id = s3_app_id();
    if (!*id || !notice)
        return false;
    inbox_result_t came =
        inbox_post(&state.inbox, id, notice->tag, notice->title, notice->line, notice->at, seconds());
    state.news |= came == INBOX_CAME || came == INBOX_WAITS;
    return came != INBOX_REFUSED;
}

void os_notify_cancel(uint16_t tag)
{
    const char *id = s3_app_id();
    if (!*id)
        return;
    inbox_cancel(&state.inbox, id, tag);
    state.news = true;
}

void s3_notify(s3_notify_t kind, const char *detail)
{
    if (kind <= 0 || kind >= S3_NOTIFY_KINDS)
        return;
    const char *title = kinds[kind].title ? s3_text(kinds[kind].title) : detail;
    const char *line = kinds[kind].line ? s3_text(kinds[kind].line) : detail;
    if (inbox_post(&state.inbox, "", (uint16_t)kind, title, line, 0, seconds()) == INBOX_REFUSED)
        return;
    if (kinds[kind].loud)
        state.say = state.inbox.come[0].serial;
    state.news = true;
}

void s3_notify_battery(int percent)
{
    enum { LOW = 15, EMPTY = 5, RISEN = 5 };
    if (percent < 0)
        return;
    if (percent >= LOW + RISEN)
        state.low = false;
    if (percent >= EMPTY + RISEN)
        state.empty = false;
    if (percent <= EMPTY && !state.empty) {
        state.empty = state.low = true; /* One of them is enough. */
        inbox_cancel(&state.inbox, "", S3_NOTIFY_BATTERY);
        s3_notify(S3_NOTIFY_EMPTY, NULL);
    } else if (percent <= LOW && !state.low) {
        state.low = true;
        s3_notify(S3_NOTIFY_BATTERY, NULL);
    }
}

static const uint8_t *icon_of(const inbox_entry_t *e)
{
    state.icon = NULL;
    if (!e->app[0])
        return e->tag < S3_NOTIFY_KINDS && kinds[e->tag].icon ? kinds[e->tag].icon->data : NULL;
    /* Works beside an open app, when the library lists nothing. */
    const os_package_t *p;
    for (unsigned page = 0; (p = s3_apps_next(&page));)
        if (!strncmp(p->id, e->app, sizeof p->id)) {
            if (p->icon)
                state.icon = (const uint8_t *)p + p->icon;
            break;
        }
    state.library = s3_apps_generation();
    return state.icon;
}

void s3_notify_look(desktop_t *d)
{
    if (locked())
        d->banner.until = 0;
    if (state.icon && state.library != s3_apps_generation()) {
        if (d->banner.icon == state.icon)
            d->banner.icon = NULL;
        state.icon = NULL;
    }
}

/* When a banner and a tone would be in the way. */
static bool quiet(void)
{
#ifdef S3_CARD
    if (s3_voice_capture() || s3_pcm_input())
        return true;
#endif
    return state.inbox.quiet || locked() || s3_app_playing();
}

static void show(desktop_t *d, const inbox_entry_t *e, int count)
{
    char words[INBOX_TEXT];
    const char *title = e->title, *line = e->line;
    if (count > 1) {
        title = shell_unread_text(s3_preferences()->language, words, sizeof words, count);
        line = e->title;
    }
    s3_banner(d, icon_of(e), title, line);
}

/* Whether the card of the app still rings. */
static bool rings(const char *id)
{
    for (unsigned i = 0; i < S3_NOTICES; ++i)
        if (s3_notice_at(i)->expired && !strncmp(s3_notice_owner(i), id, INBOX_ID))
            return true;
    return false;
}

unsigned s3_notify_step(desktop_t *d, unsigned alarms)
{
    unsigned did = 0;
    s3_wall_update(d->now);
    uint32_t now = seconds();
    if (state.gone[0]) {
        inbox_forget(&state.inbox, state.gone);
        state.gone[0] = 0;
        state.news = true;
    }
    /* An alarm is read once it is dismissed, wherever that was. */
    for (unsigned i = 0; i < state.inbox.come_n; ++i) {
        const inbox_entry_t *e = &state.inbox.come[i];
        if (e->flags & INBOX_ALARM && e->flags & INBOX_UNREAD && !rings(e->app)) {
            inbox_alarm_done(&state.inbox, e->app);
            state.news = true;
        }
    }
    bool loud;
    int came = inbox_due(&state.inbox, now, (uint32_t)(d->now / 1000000), &loud);
    state.news |= came > 0;
    /* The newest that has something to say, and how many there are. */
    const inbox_entry_t *e = loud ? &state.inbox.come[0] : NULL;
    int count = loud ? came : 0;
    for (unsigned i = 0; state.say && i < state.inbox.come_n; ++i)
        if (state.inbox.come[i].serial == state.say && !state.inbox.come[i].app[0]) {
            e = e ? e : &state.inbox.come[i];
            ++count;
        }
    state.say = 0;
    bool home = d->view == HOME && d->shell && !locked();
    if (e && !quiet()) {
        if (!home || !s3_home_notices_shown())
            show(d, e, count);
        if (!state.inbox.silent && !alarms)
            os_tone(660, 90);
        did |= S3_NOTIFY_DRAW | (loud ? S3_NOTIFY_WAKE : 0);
    }
    /* Last, so that its banner is the one that stays. The caller rings. */
    for (unsigned i = 0; i < S3_NOTICES; ++i) {
        if (!(alarms >> i & 1))
            continue;
        const s3_notice_t *n = s3_notice_at(i);
        const char *line = strcmp(n->alert, n->title) ? n->title : n->line;
        inbox_alarm(&state.inbox, s3_notice_owner(i), n->alert, line, now);
        state.news = true;
        /* Home shows the alert itself, and a locked screen shows no texts. */
        if (d->view != HOME && !locked())
            show(d, &state.inbox.come[0], 1);
        did |= S3_NOTIFY_DRAW | S3_NOTIFY_WAKE;
    }
    if (locked() && state.told != s3_notify_unread())
        did |= S3_NOTIFY_DRAW;
    state.told = (uint8_t)s3_notify_unread();
    if (state.news && home) {
        s3_home_notices();
        state.news = false;
        did |= S3_NOTIFY_DRAW;
    }
    return did;
}
