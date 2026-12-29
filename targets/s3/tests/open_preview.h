/* A file from one app to another, with the real desktop, shell, app host and
 * library. Both apps are the one below in the place of two packages, see
 * host_apps.c. Which app opens what, and the rules of the calls, have
 * test_openwith.c and test_apps.c: here the first app writes the note itself. */
#pragma once
#include "large_preview.h"
#include "lock_preview.h"
#include "../openwith.h"

enum { OPEN_FROM = 'o', OPEN_SHOP = 's' };
static struct {
    unsigned opens, closes, presses, others;
    char path[OS_PATH_MAX + 1]; /* What the app that opened last was given. */
} open_seen;
static const char *open_to = "level"; /* The app that gets the file. */

static void open_open(void *app, int64_t now)
{
    (void)app, (void)now;
    ++open_seen.opens;
    if (!os_opened(open_seen.path, sizeof open_seen.path))
        open_seen.path[0] = 0;
}

static void open_close(void *app)
{
    (void)app;
    ++open_seen.closes;
}

static bool open_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)now;
    ++*(key->kind == OS_PRESS ? &open_seen.presses : &open_seen.others);
    const char *other = strcmp(s3_app_id(), "calculator") ? "calculator" : open_to;
    if (key->kind == OS_PRESS && (key->code == OPEN_FROM || key->code == OPEN_SHOP))
        opener_ask(S3_OPEN_NOTE, "/books/a.epub", other, s3_app_id(), key->code == OPEN_SHOP);
    return key->code != OS_KEY_ESC;
}

static int64_t open_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    gfx_rect(s, 60, 40, 120, 56, (gfx_ink_t){open_seen.path[0] ? 0x67d5 : 0xfaca, 255});
    return OS_NEVER;
}

static const os_app_t open_small = {SUMIOS_API, 64, open_open, open_close, open_key, open_draw};
static const os_app_t open_large = {SUMIOS_API, OS_LARGE(4000, 160 * 1024), open_open, open_close, open_key, open_draw};

/* Turns until the wait is over. */
static void open_turns(desktop_t *d)
{
    for (int i = 0; i < 100 && d->view == OPENING; ++i) {
        d->now += 10000;
        s3_launch_step(d);
    }
}

static bool open_in(const desktop_t *d, const char *id, bool with)
{
    return d->view == APPS && !strcmp(s3_app_id(), id) && !strcmp(d->app, id) &&
           !strcmp(open_seen.path, with ? "/books/a.epub" : "") && open_seen.opens == open_seen.closes + 1;
}

static bool open_home(desktop_t *d)
{
    char path[OS_PATH_MAX + 1];
    return d->view == HOME && !*s3_app_id() && open_seen.opens == open_seen.closes && !S3_OPEN_NOTE->state &&
           !os_opened(path, sizeof path);
}

/* From home to the first app. */
static bool open_first(desktop_t *d)
{
    d->now += 1000000;
    if (d->view != HOME)
        return false;
    if (d->shell)
        return recovery_type(d, s3_preferences()->language[0] == 'p' ? "kalkulator" : "calculator") &&
               dispatch(d, S3_KEY_ENTER) && open_in(d, "calculator", false);
    s3_select(d, APPS + (unsigned)s3_apps_find("calculator"));
    return dispatch(d, S3_KEY_ENTER) && open_in(d, "calculator", false);
}

static bool open_ways(desktop_t *d)
{
    /* There, with the key that is still down kept from the new app, and back. */
    if (!open_first(d) || !dispatch(d, OPEN_FROM) || !open_in(d, open_to, true))
        return false;
    unsigned others = open_seen.others;
    if (large_key_kind(d, OPEN_FROM, OS_REPEAT) || large_key_kind(d, OPEN_FROM, OS_RELEASE) || open_seen.others != others)
        return false;
    render(d, 0);
    compose(d, "an app with a file");
    if (!dispatch(d, 'x') || !dispatch(d, S3_KEY_ESC) || !open_in(d, "calculator", false) ||
        large_key_kind(d, S3_KEY_ESC, OS_RELEASE) || !dispatch(d, S3_KEY_ESC) || !open_home(d))
        return false;

    /* One step, no chain: the second app sends its own file back to the first. */
    if (!open_first(d) || !dispatch(d, OPEN_FROM) || !dispatch(d, OPEN_FROM) || !open_in(d, "calculator", true) ||
        !dispatch(d, S3_KEY_ESC) || !open_in(d, open_to, false) || !dispatch(d, S3_KEY_ESC) || !open_home(d))
        return false;

    /* G0 goes home, and the app opened from there has no file and no way back. */
    if (!open_first(d) || !dispatch(d, OPEN_FROM) || !dispatch(d, GO_HOME) || !open_home(d) || !open_first(d) ||
        !dispatch(d, S3_KEY_ESC) || !open_home(d))
        return false;

    /* No such app any more: home, which knows its id. */
    if (!open_first(d) || !opener_ask(S3_OPEN_NOTE, "/a.epub", "nosuch", "calculator", false) || !dispatch(d, 'x') ||
        d->refused != S3_APPS_GONE || strcmp(d->app, "nosuch") || !open_home(d))
        return false;
    if (d->shell && !dispatch(d, S3_KEY_ENTER)) /* What it said. */
        return false;

    /* Its page in the Store, which this build does not have. */
    return open_first(d) && dispatch(d, OPEN_SHOP) && open_home(d) && (!d->shell || dispatch(d, S3_KEY_ENTER));
}

static void open_lock(desktop_t *d)
{
    short_press(d, 'l', OS_FN, OS_PRESS);
    short_press(d, 'l', OS_FN, OS_RELEASE);
}

static void open_unlock(desktop_t *d)
{
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
}

/* A large app waits for its memory in between. */
static bool open_waits(desktop_t *d)
{
    for (int i = 0; i < 4; ++i) {
        arena.turns = 0;
        if (!open_first(d))
            return false;
        arena.turns = 10;
        if (!dispatch(d, OPEN_FROM) || d->view != OPENING)
            return false;
        if (i == 0) { /* Given up. */
            if (!dispatch(d, S3_KEY_ESC) || !open_home(d))
                return false;
        } else if (i == 1) { /* Refused. */
            arena.refuse = true;
            open_turns(d);
            arena.refuse = false;
            arena.gives = arena.takes;
            if (d->refused != S3_APPS_BUSY || !open_home(d) || (d->shell && !dispatch(d, S3_KEY_ENTER)))
                return false;
        } else {
            if (i == 3) { /* Locked meanwhile: it opens behind the PIN, and Esc goes home. */
                open_lock(d);
                if (!s3_locked())
                    return false;
            }
            open_turns(d);
            if (!open_in(d, open_to, true))
                return false;
            if (i == 3) {
                open_unlock(d);
                if (s3_locked() || !open_in(d, open_to, true) || !dispatch(d, 'x'))
                    return false;
            }
            arena.turns = 0;
            if (!dispatch(d, S3_KEY_ESC) || (i == 2 && (!open_in(d, "calculator", false) || !dispatch(d, S3_KEY_ESC))) ||
                !open_home(d))
                return false;
        }
    }
    return true;
}

/* The page with the hosts comes before the second app and keeps the file. */
static bool open_asks(desktop_t *d)
{
    open_to = "weather";
    bool ok = consent_take() && open_first(d) && dispatch(d, OPEN_FROM) && d->view == ASKING && !*s3_app_id() &&
              dispatch(d, GO_HOME) && open_home(d) && open_first(d) && dispatch(d, OPEN_FROM) && d->view == ASKING &&
              consent_key(d, S3_KEY_ENTER) && open_in(d, "weather", true) && dispatch(d, 'x') &&
              dispatch(d, S3_KEY_ESC) && open_in(d, "calculator", false) && dispatch(d, S3_KEY_ESC) && open_home(d);
    open_to = "level";
    return ok;
}

/* Locked over the second app once it has its file. */
static bool open_locks(desktop_t *d)
{
    if (!open_first(d) || !dispatch(d, OPEN_FROM) || !open_in(d, open_to, true))
        return false;
    open_lock(d);
    if (!s3_locked())
        return false;
    open_unlock(d);
    return !s3_locked() && open_in(d, open_to, true) && dispatch(d, 'x') && dispatch(d, S3_KEY_ESC) && open_home(d);
}

/* Both launchers. The app over the lock needs the PIN. */
static bool open_preview(desktop_t *d)
{
    static const struct {
        const char *name;
        bool (*run)(desktop_t *);
        const os_app_t *app;
    } steps[] = {{"ways", open_ways, &open_small}, {"asks", open_asks, &open_small},
                 {"locks", open_locks, &open_small}, {"waits", open_waits, &open_large}};
    int64_t now = d->now;
    unsigned selection = d->selection;
    uint8_t home[S3_HOME_BYTES];
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home);
    bool ok = s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, lock_record, sizeof lock_record);
    s3_lock_restore(d->now);
    open_unlock(d);
    for (int shell = 0; shell < 2 && ok; ++shell) {
        if (shell) {
            s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES);
            s3_home_start(d, false);
            ok = d->shell;
        }
        for (unsigned i = 0; i < sizeof steps / sizeof *steps && ok; ++i) {
            host_instead = steps[i].app;
            ok = steps[i].run(d);
            if (!ok)
                fprintf(stderr, "A file for another app: %s, %s\n", steps[i].name, shell ? "shell" : "small launcher");
        }
    }
    host_instead = NULL;
    s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, NULL, 0);
    s3_lock_restore(d->now);
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? home : NULL, had);
    s3_home_start(d, false);
    ok = ok && (!d->shell || (consent_key(d, GO_HOME) && !d->shell));
    s3_select(d, selection);
    d->now = now;
    files_fixture(true);
    return ok;
}
