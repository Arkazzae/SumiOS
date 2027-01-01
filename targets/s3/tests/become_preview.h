/* An app that goes on as its other table and back (os_become), with the real
 * desktop, shell and app host: what is on the screen and where the keys go
 * meanwhile. test_large.c has what becomes of the memory. */
#pragma once
#include "large_preview.h"
#include "lock_preview.h"
#include "portal_preview.h"

enum { BECOME_KEY = 'b', BECOME_DRAW = 'd' };
static struct {
    unsigned opens, closes, keys;
    os_became_t became;
    bool draws; /* The next picture asks. */
    bool said;  /* What os_become gave last. */
    const os_app_t *open;
} become;

static const os_app_t become_small, become_large;

static void become_ask(void)
{
    become.said = os_become(become.open == &become_small ? &become_large : &become_small);
}

static void become_opened(const os_app_t *table)
{
    become.open = table;
    become.became = os_became();
    ++become.opens;
    os_typing(true);
}

static void become_open_small(void *app, int64_t now)
{
    (void)app, (void)now;
    become_opened(&become_small);
}

static void become_open_large(void *app, int64_t now)
{
    (void)app, (void)now;
    become_opened(&become_large);
}

static void become_close(void *app)
{
    (void)app;
    ++become.closes;
}

static bool become_key(void *app, const os_key_t *key, int64_t now)
{
    os_tilt_t tilt;
    (void)app, (void)now;
    ++become.keys;
    os_tilt(&tilt);
    if (key->kind == OS_PRESS && key->code == BECOME_KEY)
        become_ask();
    if (key->kind == OS_PRESS && key->code == BECOME_DRAW)
        become.draws = true;
    return key->kind == OS_PRESS && key->code == 'x';
}

static int64_t become_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    /* The picture in which it asks is not like the others. */
    gfx_rect(s, 60, 40, 120, 56,
             (gfx_ink_t){become.draws ? 0xffe0 : become.open == &become_small ? 0x67d5 : 0xfaca, 255});
    if (become.draws)
        become_ask();
    become.draws = false;
    return OS_NEVER;
}

static const os_app_t become_small = {SUMIOS_API, 64, become_open_small, become_close, become_key, become_draw};
static const os_app_t become_large = {SUMIOS_API, OS_LARGE(4000, 160 * 1024), become_open_large, become_close,
                                      become_key, become_draw};

static uint16_t become_colour(desktop_t *d)
{
    render(d, 0);
    compose(d, "an app with two tables");
    return shown[67 * GFX_W + 120];
}

static bool become_runs(desktop_t *d, const os_app_t *table, os_became_t became)
{
    return d->view == APPS && !strcmp(s3_app_id(), "calculator") && become.open == table && become.became == became &&
           become.opens == become.closes + 1 && arena.taken == (table == &become_large) && !s3_app_changes() &&
           !s3_app_changing() && become_colour(d) == (table == &become_small ? 0x67d5 : 0xfaca);
}

static bool become_home(const desktop_t *d)
{
    return d->view == HOME && !*s3_app_id() && become.opens == become.closes && arena.gives == arena.takes &&
           !s3_app_changing() && d->motion <= MOTION_IDLE;
}

static bool become_start(desktop_t *d)
{
    arena.turns = 0;
    host_instead = &become_small;
    s3_select(d, APPS + (unsigned)s3_apps_find("calculator"));
    return s3_launch(d) && become_runs(d, &become_small, OS_BECAME_NOTHING) && dispatch(d, 'x');
}

/* One turn of the runtime while there is no table: the last picture stays, no
 * key gets through, and the app is still the open one. */
static bool become_between(desktop_t *d)
{
    static const uint16_t keys[] = {S3_KEY_ENTER, S3_KEY_LEFT, S3_KEY_TAB, BECOME_KEY, 'x', 'h', ' '};
    unsigned seen = become.keys;
    if (d->view != OPENING || strcmp(s3_app_id(), "calculator") || become.opens != become.closes)
        return false;
    render(d, 0);
    if (s3_strip_piece() != (d->now < d->since + 1500000 ? 0 : 16))
        return false;
    for (unsigned i = 0; i < sizeof keys / sizeof *keys; ++i)
        for (int kind = OS_PRESS; kind <= OS_RELEASE; ++kind)
            if (large_key_kind(d, keys[i], (os_key_kind_t)kind))
                return false;
    return !large_key_kind(d, S3_KEY_ESC, OS_REPEAT) && become.keys == seen && d->view == OPENING;
}

static void become_step(desktop_t *d)
{
    d->now += 10000;
    s3_launch_step(d);
}

/* The app asks, with a key or as it draws. Then the change begins in the next
 * turn, which has something to draw even if it is only the wait. */
static bool become_asks(desktop_t *d, bool draws)
{
    d->motion = MOTION_READING; /* The sensor runs for it. */
    if (draws) {
        /* The picture in which it asks is shown, and then no other one. */
        if (!dispatch(d, BECOME_DRAW) && !become.draws)
            return false;
        if (become_colour(d) != 0xffe0 || d->next_draw != OS_NEVER || become_colour(d) != 0xffe0)
            return false;
    } else if (!dispatch(d, BECOME_KEY)) {
        return false;
    }
    /* A key before the change is for nobody, also Esc. */
    unsigned keys = become.keys;
    if (!become.said || !s3_app_changes() || d->view != APPS || !dispatch(d, 'x') || !dispatch(d, S3_KEY_ESC) ||
        become.keys != keys || d->view != APPS)
        return false;
    d->now += 10000;
    return s3_launch_step(d) && d->motion == MOTION_IDLE;
}

static bool become_goes(desktop_t *d)
{
    for (int i = 0; i < 24; ++i) {
        arena.turns = i % 4;
        if (!become_asks(d, i & 1))
            return false;
        for (int n = 0; n < i % 4; ++n) {
            if (!become_between(d))
                return false;
            become_step(d);
        }
        if (!become_runs(d, &become_large, OS_BECAME_THIS))
            return false;
        /* The key that is down belongs to the table before. */
        unsigned keys = become.keys;
        if (large_key_kind(d, BECOME_KEY, OS_REPEAT) || large_key_kind(d, BECOME_KEY, OS_RELEASE) ||
            become.keys != keys || !dispatch(d, 'x') || become.keys != keys + 1)
            return false;
        if (!become_asks(d, i & 2) || !become_runs(d, &become_small, OS_BECAME_THIS) || !dispatch(d, 'x'))
            return false;
    }
    return true;
}

/* A long wait has words in the end. Esc leads to the table before, G0 home. */
static bool become_leaves(desktop_t *d)
{
    for (int ms = 0; ms <= 2000; ms += 1000)
        for (int i = 0; i < 3; ++i) {
            arena.turns = 1000;
            if (!become_asks(d, false))
                return false;
            for (int n = 0; n < ms; n += 10)
                become_step(d);
            if (!become_between(d) || (ms == 2000 && !i && !recovery_picture(d, "become-waits")))
                return false;
            if (!i) {
                if (!dispatch(d, S3_KEY_ESC) || d->view != OPENING)
                    return false;
                become_step(d);
                if (!become_runs(d, &become_small, OS_BECAME_BACK) || !dispatch(d, 'x'))
                    return false;
                continue;
            }
            /* The second Esc comes before the table is back. */
            if ((i == 1 && (!dispatch(d, S3_KEY_ESC) || d->view != OPENING || !dispatch(d, S3_KEY_ESC))) ||
                (i == 2 && !dispatch(d, GO_HOME)) || !become_home(d) || !become_start(d))
                return false;
        }
    /* G0 after the app has asked and before anything happened. */
    return dispatch(d, BECOME_KEY) && s3_app_changes() && dispatch(d, GO_HOME) && become_home(d) &&
           !s3_launch_step(d) && become_start(d);
}

static bool become_refused(desktop_t *d)
{
    for (int turns = 0; turns < 3; ++turns) {
        arena.turns = turns;
        arena.refuse = true;
        d->refused = 0;
        bool ok = become_asks(d, false);
        for (int i = 0; ok && i <= turns; ++i) {
            ok = become_between(d);
            become_step(d);
        }
        arena.refuse = false;
        ++arena.gives;
        if (!ok || !become_runs(d, &become_small, OS_BECAME_BACK) || d->refused || !dispatch(d, 'x'))
            return false;
    }
    return true;
}

/* Locked meanwhile: the other table opens behind the clock and has no key. */
static bool become_locked(desktop_t *d)
{
    arena.turns = 5;
    if (!become_asks(d, false) || !short_press(d, 'l', OS_FN, OS_PRESS) || !s3_locked())
        return false;
    short_press(d, 'l', 0, OS_RELEASE);
    for (int i = 0; i < 5; ++i)
        become_step(d);
    unsigned keys = become.keys;
    if (d->view != APPS || become.open != &become_large || become.opens != become.closes + 1 ||
        become_colour(d) == 0xfaca || become.keys != keys)
        return false;
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    return !s3_locked() && become_runs(d, &become_large, OS_BECAME_THIS) && become.keys == keys && dispatch(d, 'x') &&
           become_asks(d, false) && become_runs(d, &become_small, OS_BECAME_THIS) && dispatch(d, 'x');
}

/* With the Portal on: the app stays, and the words come as for music. */
static bool become_portal(desktop_t *d)
{
    int takes = arena.takes;
    bool ok = portal_start(d) && dispatch(d, GO_HOME) && become_start(d);
    for (int i = 0; ok && i < 2; ++i) {
        dispatch(d, BECOME_KEY);
        ok = !become.said && !s3_app_changes() && d->view == APPS && d->denied && dispatch(d, 'x') && !d->denied &&
             become_runs(d, &become_small, OS_BECAME_NOTHING) && dispatch(d, 'x');
    }
    ok = ok && arena.takes == takes && dispatch(d, GO_HOME) && become_home(d);
    s3_portal_close();
    return portal_ended(d) && ok;
}

/* Both launchers. */
static bool become_preview(desktop_t *d)
{
    static const struct {
        const char *name;
        bool (*run)(desktop_t *);
    } steps[] = {{"to and fro", become_goes}, {"given up", become_leaves}, {"refused", become_refused},
                 {"locked", become_locked}};
    int64_t now = d->now;
    unsigned selection = d->selection;
    enum motion_view motion = d->motion;
    d->motion = MOTION_IDLE;
    uint8_t home[S3_HOME_BYTES];
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home);
    bool ok = s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, lock_record, sizeof lock_record);
    s3_lock_restore(d->now);
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    arena.gives = arena.takes;
    arena_tables[0] = &become_small;
    arena_tables[1] = &become_large;
    for (int shell = 0; shell < 2 && ok; ++shell) {
        if (shell) {
            s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES);
            s3_home_start(d, false);
            ok = d->shell;
        }
        for (unsigned i = 0; i < sizeof steps / sizeof *steps && ok; ++i) {
            ok = become_start(d) && steps[i].run(d) && dispatch(d, GO_HOME) && become_home(d);
            if (!ok)
                fprintf(stderr, "An app with two tables: %s, %s\n", steps[i].name, shell ? "shell" : "small launcher");
        }
    }
    s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, NULL, 0);
    s3_lock_restore(d->now);
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? home : NULL, had);
    s3_home_start(d, false);
    ok = ok && (!d->shell || (consent_key(d, GO_HOME) && !d->shell));
    if (ok && !(ok = become_portal(d)))
        fprintf(stderr, "An app with two tables: beside the Portal\n");
    host_instead = NULL;
    s3_select(d, selection);
    d->now = now;
    d->motion = motion;
    files_fixture(true);
    return ok;
}
