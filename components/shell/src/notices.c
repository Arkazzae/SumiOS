/* Notifications: what apps and the system had to say, newest first. */
#include "internal.h"

#include "ui/notices.h"

static inbox_t *inbox(const shell_t *sh)
{
    return sh->config->inbox;
}

int unread(const shell_t *sh)
{
    return inbox(sh) ? inbox_unread(inbox(sh)) : 0;
}

const char *shell_unread_text(const char *language, char *out, size_t size, int count)
{
    return text_unread(language, out, size, count);
}

static int find_app(const shell_t *sh, const char *id)
{
    for (int i = 0; i < sh->apps; i++) {
        shell_app_t a = app_of(sh, i);
        if (a.id && !strncmp(a.id, id, LIVE_ID))
            return i;
    }
    return -1;
}

const char *notices_app(const shell_t *sh, const char *id)
{
    int app = find_app(sh, id);
    return app >= 0 ? app_of(sh, app).name : id;
}

/* The entries and "Clear all" below them, or nothing. */
static int rows(const shell_t *sh)
{
    int n = inbox(sh)->come_n;
    return n ? n + 1 : 0;
}

static void show_row(shell_t *sh, int row, int64_t now)
{
    const inbox_t *in = inbox(sh);
    int count = rows(sh);
    row = clamp(row, 0, count ? count - 1 : 0);
    sh->notice = (uint8_t)row;
    sh->notice_held = row < in->come_n ? in->come[row].serial : 0;
    int top = clamp((int)sh->scroll.target, row - UI_NOTICES_ROWS + 1, row);
    top = clamp(top, 0, count > UI_NOTICES_ROWS ? count - UI_NOTICES_ROWS : 0);
    if (now < 0)
        ui_spring_rest(&sh->scroll, (float)top);
    else if (top != (int)sh->scroll.target)
        ui_spring_to(&sh->scroll, (float)top, now);
    redraw(sh);
}

bool shell_notices_shown(const shell_t *sh)
{
    return sh->screen == SHELL_NOTICES && sh->over < 0;
}

void shell_open_notices(shell_t *sh)
{
    if (!inbox(sh) || !sh->settings.done || sh->over >= 0 || shell_notices_shown(sh))
        return;
    if (guest_holds(sh)) /* On the way home it would break off the copy. */
        return;
    shell_go_home(sh);
    if (sh->screen != SHELL_HOME) /* A computer has the card. */
        return;
    go(sh, SHELL_NOTICES);
    inbox_seen(inbox(sh));
    ui_spring_rest(&sh->scroll, 0);
    show_row(sh, 0, -1);
}

void shell_notices(shell_t *sh)
{
    if (sh->over >= 0 || !inbox(sh))
        return;
    if (sh->screen == SHELL_NOTICES) {
        /* The selection stays on its entry. On the newest one it goes to the one that came. */
        const inbox_t *in = inbox(sh);
        int row = sh->notice_held ? sh->notice : in->come_n;
        for (int i = 0; sh->notice && sh->notice_held && i < in->come_n; i++)
            if (in->come[i].serial == sh->notice_held)
                row = i;
        inbox_seen(inbox(sh));
        show_row(sh, row, -1);
    }
    redraw(sh);
}

static void say_no(shell_t *sh, const char *title, text_t body)
{
    shell_refuse(sh, &(ui_dialog_t){title, say(sh, body), {say(sh, TEXT_OK), NULL}, 0, false});
}

static void open_entry(shell_t *sh, const inbox_entry_t *e)
{
    if (e->app[0]) {
        int app = find_app(sh, e->app);
        if (app < 0) {
            memcpy(sh->muting, e->app, sizeof sh->muting); /* The entry may move under the dialog. */
            say_no(sh, sh->muting, TEXT_NOTICES_APP_GONE);
            return;
        }
        go(sh, SHELL_LAUNCHER);
        choose_entry(sh, app);
        return;
    }
    char id[LIVE_ID];
    bool stopped = e->tag == SHELL_SAYS_STOPPED && error_name(sh, id);
    go(sh, SHELL_SETTINGS);
    open_row(sh, ROW_DEVICE);
    if (stopped)
        open_page(sh, PAGE_ERROR, 0);
}

static void ask_mute(shell_t *sh, const inbox_entry_t *e)
{
    if (!e->app[0]) {
        say_no(sh, "SumiOS", TEXT_MUTE_SYSTEM);
        return;
    }
    bool muted = inbox_is_muted(inbox(sh), e->app);
    if (!muted && inbox(sh)->muted_n == INBOX_MUTED) {
        say_no(sh, say(sh, TEXT_MUTE), TEXT_MUTE_FULL);
        return;
    }
    memcpy(sh->muting, e->app, sizeof sh->muting);
    open_dialog(sh, ASK_MUTE, NULL, muted ? TEXT_UNMUTE_BODY : TEXT_MUTE_BODY, TEXT_CANCEL,
                muted ? TEXT_UNMUTE : TEXT_MUTE, 1);
}

void notices_mute(shell_t *sh)
{
    if (inbox_is_muted(inbox(sh), sh->muting))
        inbox_unmute(inbox(sh), sh->muting);
    else
        inbox_mute(inbox(sh), sh->muting);
}

void notices_key(shell_t *sh, os_key_t key, int64_t now)
{
    inbox_t *in = inbox(sh);
    if (key.code == OS_KEY_UP || key.code == OS_KEY_DOWN) {
        show_row(sh, sh->notice + (key.code == OS_KEY_UP ? -1 : 1), now);
        return;
    }
    if (key.kind != OS_PRESS)
        return;
    if (key.code == OS_KEY_ESC) {
        go(sh, SHELL_HOME);
        return;
    }
    if (sh->notice >= in->come_n) {
        if (key.code == OS_KEY_ENTER && in->come_n) {
            inbox_clear(in);
            show_row(sh, 0, -1);
        }
        return;
    }
    const inbox_entry_t *e = &in->come[sh->notice];
    switch (key.code) {
    case OS_KEY_ENTER:
        open_entry(sh, e);
        break;
    case OS_KEY_BACKSPACE:
        inbox_remove(in, sh->notice);
        show_row(sh, sh->notice, now);
        break;
    case 'm':
    case 'M':
        ask_mute(sh, e);
        break;
    }
}

/* The time today, "yesterday", the day in the week before, and then the date. */
static const char *when(const shell_t *sh, char out[32], uint32_t seconds, int64_t at)
{
    if (!seconds || !sh->clock_known)
        return NULL;
    int32_t utc = (int32_t)(seconds / 60), local = utc + city_offset(sh->settings.city, utc);
    int32_t day = local / 1440, days = local_minutes(sh, at) / 1440 - day;
    if (!days)
        return clock_text(sh, out, local);
    if (days == 1)
        return say(sh, TEXT_SYNCED_YESTERDAY);
    if (days > 1 && days < 7) /* 1 January 1970 was a Thursday. */
        return say(sh, (text_t)(TEXT_WEEKDAY_SHORT_1 + (day + 3) % 7));
    return short_day(sh, out, day);
}

static const gfx_icon_t *system_icon(unsigned tag)
{
    return tag == SHELL_SAYS_BATTERY || tag == SHELL_SAYS_EMPTY ? &gfx_icon_battery
                                                                : &gfx_icon_settings;
}

void draw_notices(const shell_t *sh, gfx_surface_t *s, gfx_scene_t *scene, int64_t at)
{
    enum { SHOWN = UI_NOTICES_ROWS + 2 };
    const inbox_t *in = inbox(sh);
    ui_status_t bar = status(sh, NULL);
    const char *title = say(sh, TEXT_NOTICES);
    if (!in->come_n) {
        ui_notices_empty(s, &bar, title, say(sh, TEXT_NOTICES_EMPTY),
                         say(sh, TEXT_NOTICES_EMPTY_LINE));
        return;
    }
    ui_notice_t shown[SHOWN];
    gfx_icon_t icons[SHOWN];
    char times[SHOWN][32];
    float scroll = ui_spring_at(&sh->scroll, at);
    int first = clamp((int)scroll, 0, rows(sh) - 1), n = 0;
    for (; n < SHOWN && first + n < rows(sh); n++) {
        if (first + n == in->come_n) {
            shown[n] = (ui_notice_t){.title = say(sh, TEXT_NOTICES_CLEAR), .action = true};
            continue;
        }
        const inbox_entry_t *e = &in->come[first + n];
        shown[n] = (ui_notice_t){.title = e->title,
                                 .line = e->line[0] ? e->line : NULL,
                                 .when = when(sh, times[n], e->at, at),
                                 .fresh = e->flags & INBOX_FRESH};
        int app = e->app[0] ? find_app(sh, e->app) : -1;
        shell_app_t a = app >= 0 ? app_of(sh, app) : (shell_app_t){0};
        icons[n] = (gfx_icon_t){a.icon};
        shown[n].id = a.id;
        shown[n].icon = a.icon ? &icons[n] : e->app[0] ? NULL : system_icon(e->tag);
    }
    ui_notices_t list = {.status = bar,
                         .title = title,
                         .rows = shown,
                         .count = n,
                         .first = first,
                         .total = rows(sh),
                         .selected = sh->notice,
                         .scroll = (ui_frac_t)((scroll - (float)first) * UI_ONE)};
    ui_notices(s, scene, &list);
}
