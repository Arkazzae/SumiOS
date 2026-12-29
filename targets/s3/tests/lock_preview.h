/* After the pictures of the shortcuts: the PIN over everything that can be in
 * front when the device locks. Whatever that is, the picture is the same quiet
 * clock, no key gets through, and after the PIN all is as it was. The record
 * and the tries have test_lock.c, the runtime's part needs the chip. */
#pragma once
#include "shortcut_preview.h"
#include "../lock.h"
#include "../shot.h"

/* The PIN 1234 with a thousand rounds. */
static const uint8_t lock_record[S3_LOCK_BYTES] = {
    0x01, 0x00, 0x00, 0x00, 0xe8, 0x03, 0x00, 0x00, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c,
    0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0xc1, 0xb1, 0xc7, 0x15,
    0xc2, 0x3a, 0xae, 0x4e, 0x2b, 0xe6, 0xa6, 0xad, 0xfa, 0xd9, 0xda, 0x52, 0x75, 0xb2,
    0x41, 0xa6, 0x79, 0x29, 0xd0, 0x00, 0xad, 0xc3, 0x37, 0xce, 0x1b, 0x1c, 0xf7, 0x51,
};

static uint16_t lock_clock[GFX_W * GFX_H]; /* What it shows, over whatever. */

static void lock_type(desktop_t *d, const char *digits)
{
    for (; *digits; ++digits) {
        short_press(d, (unsigned char)*digits, 0, OS_PRESS);
        short_press(d, (unsigned char)*digits, 0, OS_RELEASE);
    }
    short_press(d, S3_KEY_ENTER, 0, OS_PRESS);
}

/* As the runtime does it. */
static void lock_works(desktop_t *d)
{
    while (s3_lock_working())
        if (s3_lock_step(d->now))
            s3_lock_moved(d);
}

/* Every key there is, alone and with Fn or Ctrl. None may change more than the
 * lock itself, and each time the clock comes back. */
static bool lock_deaf(desktop_t *d)
{
    static uint16_t frame[GFX_W * PIXEL_ROWS];
    static desktop_t before;
    unsigned keys = short_seen.keys, presses = large_seen.presses, others = large_seen.others;
    int form = (int)account_form.keys, asks = asking.keys;
    memcpy(frame, pixels, sizeof frame);
    memcpy(&before, d, sizeof before);
    for (unsigned held = 0; held < 3; ++held) {
        for (unsigned code = 0; code < 0x140; ++code) {
            if (held == 1 && code < 128 && strchr("-_=+mM", (int)code))
                continue; /* The volume, see lock_volume. */
            for (int kind = OS_PRESS; kind <= OS_RELEASE; ++kind)
                short_press(d, code, held == 1 ? OS_FN : held ? OS_CTRL : 0, (os_key_kind_t)kind);
            if (!s3_locked() || memcmp(&before, d, sizeof before)) {
                fprintf(stderr, "Lock: key %x with %u\n", code, held);
                return false;
            }
            if (s3_lock_view(d->now).shows == S3_LOCK_PIN)
                short_press(d, S3_KEY_ESC, 0, OS_PRESS), short_press(d, S3_KEY_ESC, 0, OS_RELEASE);
        }
    }
    dispatch(d, GO_HOME);
    return s3_locked() && !memcmp(&before, d, sizeof before) && !memcmp(frame, pixels, sizeof frame) &&
           keys == short_seen.keys && presses == large_seen.presses && others == large_seen.others &&
           form == (int)account_form.keys && asks == asking.keys;
}

/* Locks over what is in front, tries it, and comes back to the same. */
static bool lock_over(desktop_t *d, const char *name)
{
    static uint16_t was[GFX_W * GFX_H], frame[GFX_W * PIXEL_ROWS];
    d->layout_until = 0;
    render(d, 0);
    bool draws = s3_strip_piece();
    if (draws)
        compose(d, name);
    memcpy(was, shown, sizeof was);
    memcpy(frame, pixels, sizeof frame);
    unsigned view = d->view, selection = d->selection;
    char app[24];
    snprintf(app, sizeof app, "%s", s3_app_id());
    if (!short_press(d, 'l', OS_FN, OS_PRESS) || !s3_locked() || short_press(d, 'l', 0, OS_RELEASE)) {
        fprintf(stderr, "Lock over %s: Fn and L\n", name);
        return false;
    }
    render(d, 0);
    compose(d, name);
    if (memcmp(shown, lock_clock, sizeof shown) || s3_strip_piece() != 16 || !lock_deaf(d)) {
        fprintf(stderr, "Lock over %s: something shows or hears\n", name);
        return false;
    }
    lock_type(d, "4321");
    lock_works(d);
    render(d, 0);
    compose(d, name);
    bool shut = s3_locked() && d->view == view && !memcmp(frame, pixels, sizeof frame);
    lock_type(d, "1234");
    shut = shut && s3_locked();
    lock_works(d);
    /* The Enter of the PIN is still down, and nobody else's. */
    unsigned keys = short_seen.keys + large_seen.presses + large_seen.others;
    short_press(d, S3_KEY_ENTER, 0, OS_REPEAT);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    if (!shut || s3_locked() || d->view != view || d->selection != selection || strcmp(app, s3_app_id()) ||
        memcmp(frame, pixels, sizeof frame) || keys != short_seen.keys + large_seen.presses + large_seen.others) {
        fprintf(stderr, "Lock over %s: not as it was\n", name);
        return false;
    }
    render(d, 0);
    if (!!s3_strip_piece() != draws)
        return false;
    if (draws)
        compose(d, name);
    return !draws || !memcmp(was, shown, sizeof was) || *app;
}

/* With Fn as in the shell, and only the volume. */
static bool lock_volume(desktop_t *d)
{
    int loud = s3_preferences()->volume;
    s3_lock_now(d->now);
    bool ok = short_press(d, '-', OS_FN, OS_PRESS) && s3_preferences()->volume == loud - 1 &&
              short_press(d, '=', OS_FN, OS_PRESS) && s3_preferences()->volume == loud &&
              short_press(d, 'm', OS_FN, OS_PRESS) && !s3_preferences()->volume &&
              !short_press(d, 'm', OS_FN, OS_REPEAT) && short_press(d, 'm', OS_FN, OS_PRESS) &&
              s3_preferences()->volume == loud && !short_press(d, '-', 0, OS_PRESS) &&
              s3_preferences()->volume == loud && s3_locked();
    lock_type(d, "1234");
    lock_works(d);
    return ok && !s3_locked();
}

/* Nothing of a banner is on the lock, whether it was there before or comes
 * meanwhile, nor does it come back after the PIN. */
static bool lock_banner(desktop_t *d)
{
    static uint16_t was[GFX_W * GFX_H];
    s3_banner(d, gfx_icon_camera.data, "Title", "And a line");
    bool ok = short_press(d, 'l', OS_FN, OS_PRESS);
    short_press(d, 'l', 0, OS_RELEASE);
    render(d, 0);
    compose(d, "a banner before the lock");
    memcpy(was, shown, sizeof was);
    s3_banner(d, gfx_icon_camera.data, "Title", "And a line");
    render(d, 0);
    compose(d, "a banner over the lock");
    ok = ok && !memcmp(was, lock_clock, sizeof was) && !memcmp(shown, was, sizeof was);
    /* One that comes once the picture is made does not get into its strips. */
    s3_banner(d, gfx_icon_camera.data, "Title", "And a line");
    compose(d, "a banner after the lock's picture");
    ok = ok && !memcmp(shown, was, sizeof was);
    render(d, 0);
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    render(d, 0);
    return ok && !s3_locked() && !d->banner.until && !short_sheet(d);
}

/* The shortcuts where the PIN is, for the lock and for a question of Settings. */
static bool lock_shortcuts(desktop_t *d)
{
    s3_lock_ask(S3_LOCK_CHANGE, d->now);
    bool ok = !s3_locked() && s3_private(d) && !s3_shot_start(d) && d->now < d->banner.until &&
              !strcmp(d->banner.line, s3_text(TEXT_CARD_SHOT_PRIVATE));
    d->banner.until = 0;
    /* The list takes the place of the question. */
    ok = ok && short_press(d, 'n', OS_FN, OS_PRESS) && s3_home_notices_shown() &&
         s3_lock_view(d->now).shows == S3_LOCK_AWAY && !s3_private(d);
    short_press(d, 'n', 0, OS_RELEASE);
    dispatch(d, S3_KEY_ESC);
    /* One was wanted just before the lock came. */
    ok = ok && short_press(d, 'p', OS_FN, OS_PRESS) && d->shoot && s3_lock_now(d->now) && s3_private(d) &&
         !s3_shot_start(d) && !s3_shot_busy() && !d->banner.until;
    d->shoot = false;
    short_press(d, 'p', 0, OS_RELEASE);
    short_press(d, 'p', OS_FN, OS_PRESS);
    short_press(d, 'p', 0, OS_RELEASE);
    short_press(d, 'n', OS_FN, OS_PRESS);
    short_press(d, 'n', 0, OS_RELEASE);
    ok = ok && !d->shoot && !d->banner.until && !s3_home_notices_shown() && s3_locked();
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    return ok && !s3_locked() && !s3_home_notices_shown();
}

/* The timer of the app in front, which would have shown it itself, rings. It
 * is in the list as well, and read once Enter or, with `pin`, the PIN has
 * turned it off. */
static bool lock_rings(desktop_t *d, bool pin)
{
    int64_t now = d->now;
    unsigned unread = s3_notify_unread();
    s3_notice_focus(s3_app_id());
    os_card(&(os_card_t){.start = d->now, .end = d->now + 5000000, .title = "Secret", .alert = "Secret alert"});
    if (!s3_notice()->active)
        return false;
    short_press(d, 'l', OS_FN, OS_PRESS);
    d->now += 6000000;
    unsigned rang = s3_notice_tick(d->now);
    s3_lock_rings();
    s3_notify_step(d, rang);
    const inbox_entry_t *e = &s3_notify_inbox()->come[0];
    rang = rang && s3_notify_unread() == unread + 1 && e->flags & INBOX_ALARM && !strcmp(e->title, "Secret alert") &&
           !d->banner.until;
    /* Its name, and neither its title nor its words. */
    render(d, 0);
    compose(d, "a card that ended under the lock");
    bool ok = rang && s3_notice()->expired && memcmp(shown, lock_clock, sizeof shown);
    /* Enter turns it off and is not the start of a PIN; the next one is. */
    if (!pin)
        ok = ok && short_press(d, S3_KEY_ENTER, 0, OS_PRESS) && !short_press(d, S3_KEY_ENTER, 0, OS_RELEASE) &&
             !s3_notice()->expired && s3_lock_view(d->now).shows == S3_LOCK_CLOCK && s3_locked() &&
             s3_notify_step(d, 0) == S3_NOTIFY_DRAW && s3_notify_unread() == unread;
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    s3_notify_step(d, 0);
    ok = ok && !s3_notice()->expired && s3_notify_unread() == unread && s3_notify_inbox()->come_n;
    inbox_clear(s3_notify_inbox());
    d->now = now;
    return ok && !s3_locked();
}

/* The runtime closes the app under the lock, as when its sound fails. */
static bool lock_leaves(desktop_t *d)
{
    short_press(d, 'l', OS_FN, OS_PRESS);
    short_press(d, 'l', 0, OS_RELEASE);
    s3_leave(d);
    bool ok = s3_locked() && d->view == HOME && !*s3_app_id();
    render(d, 0);
    compose(d, "an app that ended under the lock");
    ok = ok && !memcmp(shown, lock_clock, sizeof shown) && lock_deaf(d);
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    render(d, 0);
    compose(d, "home after an app that ended under the lock");
    return ok && !s3_locked() && d->view == HOME;
}

/* In the way of the owner: the row, the page, the PIN twice, another choice. */
static bool lock_settings(desktop_t *d)
{
    bool polish = s3_preferences()->language[0] == 'p';
    s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, NULL, 0);
    s3_lock_restore(d->now);
    /* Without a PIN it is a letter like any other, and home starts a search. */
    short_press(d, 'l', OS_FN, OS_PRESS);
    short_press(d, 'l', 0, OS_RELEASE);
    if (s3_locked() || memchr(d->shortcuts, 'l', sizeof d->shortcuts) || !dispatch(d, GO_HOME) ||
        !recovery_type(d, polish ? "blokada ekranu" : "screen lock") || !dispatch(d, S3_KEY_ENTER) ||
        !settings_picture(d, "lock-settings-off"))
        return false;
    /* G0 and Esc drop the question. */
    if (!dispatch(d, S3_KEY_ENTER) || s3_lock_view(d->now).shows != S3_LOCK_PIN || !settings_picture(d, "lock-new") ||
        !dispatch(d, S3_KEY_ESC) || s3_lock_view(d->now).shows != S3_LOCK_AWAY || !dispatch(d, S3_KEY_ENTER) ||
        s3_lock_view(d->now).shows != S3_LOCK_PIN)
        return false;
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    lock_type(d, "1234");
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    lock_type(d, "1234");
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    lock_works(d);
    render(d, 0);
    if (!s3_lock_set() || s3_locked() || !settings_picture(d, "lock-settings") || !dispatch(d, S3_KEY_RIGHT) ||
        s3_lock_when() != S3_LOCK_MINUTE || !settings_picture(d, "lock-settings-minute"))
        return false;
    dispatch(d, S3_KEY_DOWN);
    dispatch(d, S3_KEY_DOWN);
    return dispatch(d, S3_KEY_ENTER) && s3_lock_view(d->now).wants == S3_LOCK_PRESENT && dispatch(d, GO_HOME) &&
           s3_lock_view(d->now).shows == S3_LOCK_AWAY && s3_lock_set() && !s3_locked();
}

/* What must end first: the lock comes with its end. */
static bool lock_owed(desktop_t *d)
{
    int card = (int)d->card;
    d->card = CARD_BUSY;
    bool ok = short_press(d, 'l', OS_FN, OS_PRESS) && !s3_locked() && !s3_lock_tick(d->now, 0, s3_lock_waits(d));
    short_press(d, 'l', 0, OS_RELEASE);
    d->card = CARD_CLOSED;
    ok = ok && s3_lock_tick(d->now, -1, s3_lock_waits(d)) && s3_locked();
    d->card = card;
    lock_type(d, "1234");
    lock_works(d);
    return ok && !s3_locked();
}

/* An app that is on its way opens under the lock and is not seen or heard. */
static bool lock_opening(desktop_t *d)
{
    int64_t now = d->now;
    arena.turns = 5;
    host_instead = &large_app;
    s3_select(d, APPS + (unsigned)s3_apps_find("calculator"));
    bool ok = dispatch(d, S3_KEY_ENTER) && d->view == OPENING && short_press(d, 'l', OS_FN, OS_PRESS);
    short_press(d, 'l', 0, OS_RELEASE);
    unsigned opens = large_seen.opens;
    large_turns(d, 400);
    d->now = now;
    render(d, 0);
    compose(d, "an app that opened under the lock");
    ok = ok && d->view == APPS && large_seen.opens == opens + 1 && s3_locked() &&
         !memcmp(shown, lock_clock, sizeof shown) && lock_deaf(d);
    lock_type(d, "1234");
    lock_works(d);
    ok = ok && !s3_locked() && large_runs(d, true, "lock-opened");
    host_instead = NULL;
    return ok;
}

/* An event that means no key would end a page of the system that is over. */
static bool lock_nothing(desktop_t *d)
{
    short_press(d, 'l', OS_FN, OS_PRESS);
    short_press(d, 'l', 0, OS_RELEASE);
    d->view = SYSTEM;
    bool ok = true;
    for (int kind = OS_PRESS; kind <= OS_RELEASE; ++kind)
        ok = ok && !short_press(d, 0, 0, (os_key_kind_t)kind) && d->view == SYSTEM && s3_locked();
    d->view = HOME;
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    return ok && !s3_locked();
}

/* A game stays open for more than a minute and is not asked for a picture. The
 * key that was down reaches it once it is up, or its note would never end. */
static bool lock_long(desktop_t *d)
{
    int64_t now = d->now;
    render(d, 0);
    short_press(d, 'a', 0, OS_PRESS);
    unsigned draws = short_seen.draws, keys = short_seen.keys;
    short_press(d, 'l', OS_FN, OS_PRESS);
    short_press(d, 'l', 0, OS_RELEASE);
    bool ok = !short_press(d, 'a', 0, OS_REPEAT) && short_seen.keys == keys;
    short_press(d, 'a', 0, OS_RELEASE);
    ok = ok && short_seen.keys == keys + 1 && short_seen.last.code == 'a' && short_seen.last.kind == OS_RELEASE;
    for (unsigned i = 0; i < 700; ++i) {
        d->now += 100000;
        s3_lock_tick(d->now, -1, s3_lock_waits(d));
        s3_lock_moved(d);
        render(d, 0);
        ok = ok && s3_locked() && d->view == APPS && d->next_draw > d->now;
    }
    ok = ok && short_seen.draws == draws && short_seen.keys == keys + 1;
    d->now = now;
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    render(d, 0);
    return ok && !s3_locked() && d->view == APPS && short_seen.draws == draws + 1;
}

/* No request of a browser opens an app today. Were one to do it, or anything
 * else, the app, its question and a refusal all stay behind the PIN. */
static bool lock_launch(desktop_t *d, const char *app, unsigned view)
{
    int64_t now = d->now;
    short_press(d, 'l', OS_FN, OS_PRESS);
    short_press(d, 'l', 0, OS_RELEASE);
    s3_select(d, APPS + (unsigned)s3_apps_find(app));
    s3_launch(d);
    bool ok = true;
    for (unsigned i = 0; i < 200; ++i) {
        render(d, 0);
        compose(d, "a launch under the lock");
        ok = ok && s3_locked() && !memcmp(shown, lock_clock, sizeof shown);
        if (d->view != OPENING)
            break;
        d->now += 10000; /* Within the minute that the clock shows. */
        s3_launch_step(d);
    }
    d->now = now;
    ok = ok && d->view == view && lock_deaf(d);
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    render(d, 0);
    compose(d, "after a launch under the lock");
    return ok && !s3_locked() && d->view == view && memcmp(shown, lock_clock, sizeof shown);
}

static bool lock_launches(desktop_t *d)
{
    /* At once and after a wait, then with keys and a picture of its own. */
    for (int turns = 0; turns <= 40; turns += 40) {
        arena.turns = turns;
        host_instead = &large_app;
        bool ok = lock_launch(d, "calculator", APPS) && large_runs(d, false, "lock-launched");
        host_instead = NULL;
        if (!ok)
            return false;
    }
    arena.turns = 2;
    arena.refuse = true;
    host_instead = &large_app;
    bool ok = lock_launch(d, "calculator", HOME) && d->refused == S3_APPS_BUSY && !*s3_app_id();
    host_instead = NULL;
    arena.refuse = false;
    arena.gives = arena.takes;
    return ok && consent_take() && lock_launch(d, "weather", ASKING) && dispatch(d, GO_HOME) && d->view == HOME;
}

/* The step of the runtime, and what the computer gets of it: a keyboard report's
 * first key, 0 for a release, -1 for nothing. */
static int lock_usb(void)
{
    static uint32_t ms = 1;
    uint8_t packet[64];
    s3_hid_step(++ms);
    int n = usb_model_take(1, packet);
    return n == 9 && packet[0] == 1 ? packet[3] : -1;
}

static void lock_request(unsigned code)
{
    uint8_t packet[64];
    usb_model_setup(0, code, 1, 0, 0);
    lock_usb();
    usb_model_take(0, packet);
    lock_usb();
}

/* Keyboard has a key down on a computer. The lock lets it go, takes the port
 * away, and the app has it again after the PIN. */
static bool lock_types(desktop_t *d)
{
    os_hid_t link;
    usb_model_init();
    s3_select(d, APPS + (unsigned)s3_apps_find("keyboard"));
    bool ok = dispatch(d, S3_KEY_ENTER) && d->view == APPS;
    short_press(d, 'u', OS_CTRL, OS_PRESS);
    short_press(d, 'u', OS_CTRL, OS_RELEASE);
    for (unsigned i = 0; i < 30; ++i)
        lock_usb();
    usb_model_event(3u << 12);
    lock_usb();
    lock_request(5);
    lock_request(9);
    os_hid_state(&link);
    ok = ok && link.online;
    render(d, 0);
    short_press(d, 'a', 0, OS_PRESS);
    ok = ok && lock_usb() == 4;
    lock_usb();
    short_press(d, 'b', 0, OS_PRESS); /* Still waits when the lock comes. */
    short_press(d, 'l', OS_FN, OS_PRESS);
    short_press(d, 'l', 0, OS_RELEASE);
    ok = ok && s3_locked() && s3_hid_draining();
    unsigned up = 0;
    for (unsigned i = 0; i < 200; ++i) {
        s3_lock_moved(d);
        int key = lock_usb();
        ok = ok && key <= 0;
        up += key == 0;
    }
    ok = ok && up == 1 && !s3_hid_pending() && usb_model_restored();
    short_press(d, 'a', 0, OS_RELEASE);
    d->now += 1000000;
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    render(d, 0);
    ok = ok && !s3_locked() && s3_hid_pending() && dispatch(d, GO_HOME) && d->view == HOME;
    for (unsigned i = 0; i < 100; ++i)
        ok = lock_usb() < 0 && ok;
    return ok && !s3_hid_pending() && usb_model_restored();
}

static bool lock_preview(desktop_t *d)
{
    static const uint8_t first[S3_HOME_BYTES] = {1, 1, 1, 0, 0, 0};
    int64_t now = d->now;
    unsigned selection = d->selection;
    uint8_t home[S3_HOME_BYTES];
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home);
    files_fixture(true);
#define STEP(ok) do { if (!(ok)) { fprintf(stderr, "Lock: %s\n", #ok); return false; } } while (0)
/* The clock may not move between two pictures that are compared. */
#define OVER(name) STEP((d->now = now, lock_over(d, name)))
    STEP(s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, first, sizeof first));
    s3_home_start(d, false);
    STEP(d->shell && s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, lock_record, sizeof lock_record));
    /* As a start: nothing but the clock, before any key. */
    s3_lock_restore(now);
    s3_lock_moved(d);
    STEP(s3_locked() && recovery_picture(d, "lock-clock"));
    memcpy(lock_clock, shown, sizeof shown);
    lock_type(d, "1234");
    lock_works(d);
    short_press(d, S3_KEY_ENTER, 0, OS_RELEASE);
    STEP(!s3_locked());

    OVER("lock-home");
    STEP(dispatch(d, S3_KEY_RIGHT));
    OVER("lock-launcher");
    STEP(dispatch(d, GO_HOME) && recovery_type(d, "zz"));
    OVER("lock-search");
    STEP(dispatch(d, GO_HOME) && settings_open(d, AT_DEVICE) && dispatch(d, S3_KEY_ENTER));
    OVER("lock-page");
    STEP(dispatch(d, GO_HOME) && lock_volume(d) && lock_banner(d) && lock_owed(d) && lock_nothing(d));
    STEP(lock_settings(d) && lock_shortcuts(d));
    STEP(s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, lock_record, sizeof lock_record));
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? home : NULL, had);
    s3_home_start(d, false);
    STEP(!d->shell);

    /* The small launcher and what is behind it. */
    OVER("lock-small");
    for (unsigned view = COUNTDOWN; view < APPS; ++view) {
        s3_select(d, view);
        STEP(dispatch(d, S3_KEY_ENTER));
        OVER("lock-tool");
        STEP(dispatch(d, GO_HOME) && d->view == HOME);
    }
    s3_select(d, SYSTEM);
    STEP(dispatch(d, S3_KEY_ENTER));
    d->setting_time = true;
    OVER("lock-time");
    d->setting_time = false;
    s3_crash_t crash;
    STEP(recovery_crash(&crash, "snake") && dispatch(d, 'E') && d->crash);
    OVER("lock-crash");
    STEP(dispatch(d, GO_HOME));
    d->stopped = true;
    OVER("lock-stopped");
    d->stopped = false;
    s3_app_save(S3_SYSTEM_ID, "crash", NULL, 0);

    /* An app that draws only what changed, and the words over it. */
    host_instead = &short_app;
    s3_select(d, APPS + (unsigned)s3_apps_find("calculator"));
    STEP(dispatch(d, S3_KEY_ENTER) && d->view == APPS);
    OVER("lock-app");
    d->audio_error = AUDIO_FAILED;
    OVER("lock-words");
    d->audio_error = AUDIO_OK;
    d->now = now;
    STEP(lock_rings(d, false) && lock_rings(d, true) && lock_leaves(d));
    s3_select(d, APPS + (unsigned)s3_apps_find("snake"));
    STEP(dispatch(d, S3_KEY_ENTER) && s3_app_game());
    OVER("lock-game");
    d->now = now;
    STEP(lock_long(d));
    STEP(dispatch(d, GO_HOME));
    host_instead = NULL;
    STEP(lock_types(d));
    d->now = now;

    /* The question before an app, the form of an account, an app on its way. */
    STEP(consent_take());
    s3_select(d, APPS + (unsigned)s3_apps_find("weather"));
    STEP(dispatch(d, S3_KEY_ENTER) && d->view == ASKING);
    OVER("lock-ask");
    STEP(dispatch(d, GO_HOME) && s3_account_list(d));
    OVER("lock-form");
    STEP(dispatch(d, GO_HOME) && d->view == HOME && lock_opening(d));
    d->now = now;
    STEP(lock_launches(d));
    STEP(portal_start(d));
    OVER("lock-portal");
    STEP(dispatch(d, GO_HOME) && s3_portal_on());
    s3_portal_close();
    STEP(portal_ended(d));
#undef OVER
#undef STEP
    s3_app_save(S3_SYSTEM_ID, S3_LOCK_KEY, NULL, 0);
    s3_lock_restore(now);
    s3_select(d, selection);
    d->now = now;
    files_fixture(true);
    return !s3_locked() && d->view == HOME;
}
