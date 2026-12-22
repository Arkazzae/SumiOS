/* After the pictures of the consent page: a large app from both launchers,
 * over the model of the arena. The desktop, the shell, the library and the
 * app host are the real ones. The app takes the place of a package that is in
 * the library, see host_apps.c. */
#pragma once
#include "arena_model.h"
#include "consent_preview.h"
#include "drive_preview.h"

extern const os_app_t *host_instead;

static struct {
    unsigned opens, closes, presses, others;
} large_seen;

/* A checksum of the block as a colour, so the memory is in the picture. */
static uint16_t large_colour(void)
{
    size_t size;
    const uint8_t *block = os_memory(&size);
    unsigned sum = 0;
    for (size_t i = 0; block && i < size; i += 64)
        sum = sum * 31 + block[i];
    return (uint16_t)(sum | 0x8410);
}

static void large_open(void *app, int64_t now)
{
    size_t size;
    uint8_t *block = os_memory(&size);
    (void)now;
    arena_must(app == arena.state && block == arena.block && size >= 160 * 1024 &&
               arena_all(app, 4000, 0) && arena_all(block, size, 0), "an app opened without its memory");
    for (size_t i = 0; i < size; ++i)
        block[i] = (uint8_t)(i * 7 + 1);
    memset(app, 0x5A, 4000);
    ++large_seen.opens;
}

static void large_close(void *app)
{
    arena_must(app == arena.state && arena.taken, "closed without its memory");
    ++large_seen.closes;
}

static bool large_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)now;
    ++*(key->kind == OS_PRESS ? &large_seen.presses : &large_seen.others);
    return key->code != OS_KEY_ESC;
}

static int64_t large_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    gfx_rect(s, 60, 40, 120, 56, (gfx_ink_t){large_colour(), 255});
    return OS_NEVER;
}

static const os_app_t large_app = {SUMIOS_API, OS_LARGE(4000, 160 * 1024), large_open, large_close,
                                   large_key, large_draw};

static bool large_key_kind(desktop_t *d, int key, os_key_kind_t kind)
{
    return dispatch_event(d, &(os_key_t){.code = (uint16_t)key, .kind = kind});
}

/* Keys that must reach nobody: not home behind it, not the app before it. */
static bool large_deaf(desktop_t *d)
{
    static const uint16_t keys[] = {S3_KEY_ENTER, S3_KEY_LEFT, S3_KEY_RIGHT, S3_KEY_UP, S3_KEY_DOWN, S3_KEY_TAB,
                                    'a', 'h', ' ', '0'};
    static desktop_t before;
    memcpy(&before, d, sizeof before);
    for (unsigned i = 0; i < sizeof keys / sizeof *keys; ++i)
        for (int kind = OS_PRESS; kind <= OS_RELEASE; ++kind)
            if (large_key_kind(d, keys[i], (os_key_kind_t)kind))
                return false;
    return !large_key_kind(d, S3_KEY_ESC, OS_REPEAT) && !large_key_kind(d, S3_KEY_ESC, OS_RELEASE) &&
           !memcmp(&before, d, sizeof before) && arena.taking && !*s3_app_id();
}

/* Turns of 10 ms until the wait is over or `ms` have passed. */
static void large_turns(desktop_t *d, int ms)
{
    for (; ms > 0 && d->view == OPENING; ms -= 10) {
        int readies = arena.readies;
        unsigned opens = large_seen.opens;
        d->now += 10000;
        bool drew = s3_launch_step(d);
        arena_must(drew == (d->view != OPENING), "a turn that says nothing about its picture");
        arena_must(arena.readies - readies == (int)(large_seen.opens - opens), "opened in another turn than READY");
    }
}

/* The app that is open now: what is held from before does not reach it, the
 * next press does. Then its picture and its end. */
static bool large_runs(desktop_t *d, bool waited, const char *picture)
{
    unsigned presses = large_seen.presses, others = large_seen.others, closes = large_seen.closes;
    int gives = arena.gives;
    if (d->view != APPS || !*s3_app_id() || !arena.taken || s3_launch_step(d))
        return false;
    if (waited && (large_key_kind(d, S3_KEY_ENTER, OS_REPEAT) || large_key_kind(d, S3_KEY_ENTER, OS_RELEASE) ||
                   large_seen.others != others))
        return false;
    if (!large_key_kind(d, 'a', OS_PRESS) || !large_key_kind(d, 'a', OS_RELEASE) ||
        large_seen.presses != presses + 1 || large_seen.others != others + 1 || !recovery_picture(d, picture) ||
        shown[67 * GFX_W + 120] != large_colour() || shown[10 * GFX_W + 10])
        return false;
    return dispatch(d, S3_KEY_ESC) && d->view == HOME && large_seen.closes == closes + 1 &&
           arena.gives == gives + 1 && !arena.taken && !*s3_app_id();
}

/* `enter` puts the desktop at the wait: from home, or from the question. */
static bool large_waits(desktop_t *d, bool (*enter)(desktop_t *), const char *picture)
{
    int64_t now = d->now;
    /* Cancelled by both keys, in the silence and under the words. */
    for (int i = 0; i < 4; ++i) {
        arena.turns = 100;
        int gives = arena.gives;
        if (!enter(d) || d->view != OPENING)
            return false;
        render(d, 0);
        if (s3_strip_piece() || d->next_draw != d->since + 300000 || !large_deaf(d))
            return false;
        large_turns(d, i < 2 ? 100 : 400);
        if (i >= 2 && !recovery_picture(d, picture))
            return false;
        if (!!s3_strip_piece() != (i >= 2) || !large_deaf(d) || !dispatch(d, i % 2 ? GO_HOME : S3_KEY_ESC) ||
            d->view != HOME || arena.gives != gives + 1 || arena.taking || large_seen.opens != large_seen.closes)
            return false;
        render(d, 0);
        compose(d, "home after a wait");
    }
    /* Opened in the first turn, in the silence and after the words. */
    for (int turns = 0; turns <= 60; turns += 30) {
        arena.turns = turns;
        if (!enter(d))
            return false;
        bool waited = turns || d->held;
        if ((d->view == OPENING) != (turns != 0))
            return false;
        large_turns(d, 1000);
        if (!large_runs(d, waited, "large-app"))
            return false;
        render(d, 0);
        compose(d, "home after a large app");
    }
    d->now = now;
    return true;
}

static bool large_enter(desktop_t *d)
{
    return dispatch(d, S3_KEY_ENTER);
}

static const char *large_word;
static bool large_search(desktop_t *d)
{
    return recovery_type(d, large_word) && dispatch(d, S3_KEY_ENTER);
}

/* Through the question of an app that lost its permission. It stays
 * unanswered, and then the owner gives the permission back. */
static bool large_asked(desktop_t *d)
{
    return consent_take() && dispatch(d, S3_KEY_ENTER) && d->view == ASKING && !arena.taking &&
           dispatch(d, S3_KEY_ESC);
}

static bool large_agreed(desktop_t *d)
{
    return consent_take() && dispatch(d, S3_KEY_ENTER) && d->view == ASKING && consent_key(d, S3_KEY_ENTER);
}

static bool large_small(desktop_t *d)
{
    static uint16_t before[GFX_W * GFX_H];
    int asks = s3_apps_find("weather"), plain = s3_apps_find("calculator");
    if (asks < 0 || plain < 0 || d->view != HOME || d->shell)
        return false;
    files_fixture(true);
    s3_select(d, APPS + (unsigned)plain);
    render(d, 0);
    compose(d, "home before a large app");
    memcpy(before, shown, sizeof before);
    if (!large_waits(d, large_enter, "large-opening"))
        return false;
    render(d, 0);
    compose(d, "home after large apps");
    if (memcmp(before, shown, sizeof before))
        return false;
    /* Refused: home without a word, as this launcher does for every app. */
    arena.turns = 2;
    arena.refuse = true;
    bool ok = large_enter(d) && d->view == OPENING;
    large_turns(d, 1000);
    arena.refuse = false;
    arena.gives = arena.takes;
    if (!ok || d->view != HOME || d->refused != S3_APPS_BUSY || *s3_app_id())
        return false;
    s3_select(d, APPS + (unsigned)asks);
    return large_waits(d, large_enter, "large-opening-official") &&
           large_waits(d, large_asked, "large-opening-asked") && large_waits(d, large_agreed, "large-opening-agreed");
}

/* The dialog with the reason, known by its button. Enter closes it and does
 * nothing else. */
static bool large_told(desktop_t *d, const char *picture)
{
    enum { BUTTON = 104 * GFX_W + 60 };
    int takes = arena.takes;
    if (d->view != HOME || !recovery_picture(d, picture) || shown[BUTTON] != 0xFFFF ||
        !dispatch(d, S3_KEY_ENTER) || d->view != HOME || arena.takes != takes)
        return false;
    render(d, 0);
    compose(d, "after a refusal");
    return shown[BUTTON] != 0xFFFF;
}

/* The computer gets the card while the app waits: the launch ends and says so.
 * Then the card comes back, and the app opens. */
static bool large_drive(desktop_t *d)
{
    uint32_t ms = 1;
    unsigned opens = large_seen.opens;
    int gives = arena.gives;
    usb_model_init();
    arena.turns = 100;
    if (!large_search(d) || d->view != OPENING)
        return false;
    large_turns(d, 100);
    s3_drive_give();
    while (!blocks_lent() && ms < 100 && d->view == OPENING)
        s3_drive_step(ms++);
    if (!blocks_lent() || !large_deaf(d))
        return false;
    large_turns(d, 10);
    if (d->refused != S3_APPS_NO_CARD || arena.taking || arena.gives != gives + 1 ||
        large_seen.opens != opens || !large_told(d, "large-drive") ||
        !drive_steps(&ms, LINK_DRIVE_WAITING))
        return false;
    s3_drive_take();
    if (!drive_steps(&ms, LINK_DRIVE_BACK) || blocks_lent() || !usb_model_restored())
        return false;
    s3_drive_close();
    s3_home_drive();
    arena.turns = 3;
    if (!large_search(d))
        return false;
    large_turns(d, 1000);
    return large_runs(d, true, "large-app");
}

static bool large_shell(desktop_t *d)
{
    uint8_t home[S3_HOME_BYTES];
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home);
    if (!s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES))
        return false;
    s3_home_start(d, false);
    large_word = s3_preferences()->language[0] == 'p' ? "kalkulator" : "calculator";
    if (!d->shell || !large_waits(d, large_search, "large-opening-shell"))
        return false;
    /* Refused at once and after a wait: the reason, and it opens after that. */
    for (int turns = 0; turns < 3; turns += 2) {
        arena.turns = turns;
        arena.refuse = true;
        bool ok = large_search(d);
        large_turns(d, 1000);
        arena.refuse = false;
        arena.gives = arena.takes;
        if (!ok || d->refused != S3_APPS_BUSY || !large_told(d, "large-busy"))
            return false;
    }
    if (!large_waits(d, large_search, "large-opening-shell") || !large_drive(d))
        return false;
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? home : NULL, had);
    s3_home_start(d, false);
    return !d->shell || (consent_key(d, GO_HOME) && !d->shell);
}

static bool large_preview(desktop_t *d)
{
    int64_t now = d->now;
    unsigned selection = d->selection;
    int count = s3_apps_count();
    host_instead = &large_app;
    bool ok = large_small(d) && large_shell(d);
    host_instead = NULL;
    /* An ordinary app afterwards has the page as before. */
    int k = s3_apps_find("calculator");
    s3_select(d, APPS + (unsigned)k);
    ok = ok && dispatch(d, S3_KEY_ENTER) && d->view == APPS && !os_memory(NULL) && dispatch(d, GO_HOME) &&
         s3_apps_count() == count && arena.gives == arena.takes;
    s3_select(d, selection);
    d->now = now;
    files_fixture(true);
    return ok;
}
