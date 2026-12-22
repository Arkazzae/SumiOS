/* After the pictures of large apps: the Portal over USB behind the shell and
 * the apps, over the model of the port. The desktop, the shell, the library,
 * the app host and the Portal are the real ones. test_net.py has the browser. */
#pragma once
#include "large_preview.h"
#include "sumios/devices.h"

static uint32_t portal_ms;

/* The step of the runtime between two pictures. */
static void portal_turns(desktop_t *d, unsigned n)
{
    while (n--)
        s3_portal_turn(d, portal_ms++);
}

static void portal_control(desktop_t *d, unsigned type, unsigned code, unsigned value, unsigned index)
{
    uint8_t packet[64];
    usb_model_setup(type, code, value, index, 0);
    portal_turns(d, 1);
    usb_model_take(0, packet);
    portal_turns(d, 1);
}

/* The computer finds the network card. */
static bool portal_link(desktop_t *d)
{
    uint8_t packet[64];
    portal_turns(d, 30);
    usb_model_event(3u << 12);
    portal_turns(d, 1);
    portal_control(d, 0, 5, 1, 0);
    portal_control(d, 0, 9, 1, 0);
    portal_control(d, 1, 11, 1, 1);
    for (int i = 0; i < 4; ++i) {
        usb_model_take(1, packet);
        portal_turns(d, 1);
    }
    return s3_portal()->state == USB_LISTEN;
}

/* From the small launcher, as the owner does it. */
static bool portal_card(desktop_t *d)
{
    if (d->view != HOME || d->shell)
        return false;
    s3_select(d, SYSTEM);
    return dispatch(d, S3_KEY_ENTER) && dispatch(d, 'C');
}

static bool portal_start(desktop_t *d)
{
    usb_model_init();
    return portal_card(d) && !d->portal && d->card == CARD_CHOOSE && dispatch(d, 'P') && d->portal &&
           s3_portal_on() && recovery_picture(d, "portal-wait") && portal_link(d) &&
           recovery_picture(d, "portal-code") && !dispatch(d, S3_KEY_ENTER) && !dispatch(d, 'I');
}

static bool portal_ended(desktop_t *d)
{
    portal_turns(d, 30);
    return !s3_portal_on() && !s3_portal_pending() && s3_portal()->state == USB_OFF && usb_model_restored();
}

/* System, C brings the page with the same code back, and nothing else. */
static bool portal_again(desktop_t *d)
{
    char code[sizeof s3_portal()->code];
    memcpy(code, s3_portal()->code, sizeof code);
    s3_select(d, SYSTEM);
    return dispatch(d, S3_KEY_ENTER) && recovery_picture(d, "portal-system") && dispatch(d, 'C') && d->portal &&
           !memcmp(code, s3_portal()->code, sizeof code) && code[0] && !dispatch(d, S3_KEY_ENTER) &&
           !dispatch(d, 'U') && s3_transfer()->state == LINK_CLOSED && dispatch(d, GO_HOME) && !d->portal &&
           d->view == HOME && s3_portal()->state == USB_LISTEN;
}

static struct {
    int opens, closes, keys;
    bool ready, always; /* Asks when it opens, and in every picture. */
} asking;

static bool ask_music(void)
{
    static const os_track_t track = {.source = "/music/a.mp3", .title = "A"};
    return os_play(&track, 1, 0);
}

static void ask_open(void *app, int64_t now)
{
    (void)app, (void)now;
    ++asking.opens;
    if (asking.ready)
        ask_music();
}

static void ask_close(void *app)
{
    (void)app;
    ++asking.closes;
}

static bool ask_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)now;
    if (key->kind != OS_PRESS)
        return false;
    ++asking.keys;
    return key->code == 'h' ? !os_hid(OS_HID_USB) : key->code == 'p' && !ask_music();
}

static int64_t ask_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    if (asking.always)
        ask_music();
    gfx_rect(s, 60, 40, 120, 56, (gfx_ink_t){0xF81F, 255});
    return OS_NEVER;
}

static const os_app_t ask_app = {SUMIOS_API, 64, ask_open, ask_close, ask_key, ask_draw};

/* The words that something waits for the Portal. A key takes them away, and
 * nobody else gets it. */
static bool portal_told(desktop_t *d, const char *picture)
{
    int keys = asking.keys;
    if (!d->denied || !recovery_picture(d, picture) || !dispatch(d, 'p') || d->denied || asking.keys != keys)
        return false;
    render(d, 0);
    compose(d, "after the words about the Portal");
    return true;
}

static bool portal_app(desktop_t *d)
{
    return *s3_app_id() && d->view == APPS && recovery_picture(d, "portal-app") && shown[67 * GFX_W + 120] == 0xF81F;
}

static bool portal_apps(desktop_t *d)
{
    unsigned calculator = APPS + (unsigned)s3_apps_find("calculator");
    /* A small one as ever, while the Portal goes on. */
    s3_select(d, calculator);
    if (!dispatch(d, S3_KEY_ENTER) || d->view != APPS || !dispatch(d, '7'))
        return false;
    portal_turns(d, 50);
    if (!recovery_picture(d, "portal-calculator") || !dispatch(d, GO_HOME) || *s3_app_id())
        return false;

    /* A large one is refused before it takes anything. */
    host_instead = &large_app;
    int takes = arena.takes;
    unsigned opens = large_seen.opens;
    s3_select(d, calculator);
    bool ok = dispatch(d, S3_KEY_ENTER) && d->view == HOME && !*s3_app_id() && portal_told(d, "portal-first") &&
              d->view == HOME && arena.takes == takes && large_seen.opens == opens;

    /* Music and the USB keyboard, on a key. The app stays open under it. */
    host_instead = &ask_app;
    s3_select(d, APPS + (unsigned)s3_apps_find("keyboard")); /* Only this one gets the port. */
    ok = ok && dispatch(d, S3_KEY_ENTER) && portal_app(d) && !d->denied;
    for (const char *key = "phph"; ok && *key; ++key)
        ok = dispatch(d, *key) && portal_told(d, "portal-first") && portal_app(d);
    /* G0 does not go home at once either: the words are first. */
    ok = ok && dispatch(d, 'p') && d->denied && dispatch(d, GO_HOME) && *s3_app_id() && dispatch(d, GO_HOME) &&
         !*s3_app_id() && d->view == HOME;

    /* When it opens, and then in every picture: said once for each key. */
    asking.ready = asking.always = true;
    ok = ok && dispatch(d, S3_KEY_ENTER) && *s3_app_id() && portal_told(d, "portal-first") && portal_app(d) &&
         !d->denied && portal_app(d) && !d->denied && !dispatch(d, 'x');
    if (ok) {
        render(d, 0);
        ok = portal_told(d, "portal-first");
    }
    asking.ready = asking.always = false;

    /* The Portal ends under the words: no memory for them, the app is back. */
    ok = ok && dispatch(d, 'p') && d->denied;
    if (ok) {
        s3_portal_close();
        ok = portal_ended(d) && portal_app(d) && !d->denied && dispatch(d, GO_HOME) && asking.opens == asking.closes;
    }
    host_instead = NULL;
    return ok;
}

static bool portal_cable(desktop_t *d)
{
    /* Pulled while an app is open: the app stays, and nothing is left. */
    s3_select(d, APPS + (unsigned)s3_apps_find("calculator"));
    if (!dispatch(d, S3_KEY_ENTER) || d->view != APPS)
        return false;
    usb_model_event(1u << 12);
    portal_turns(d, 2);
    if (!portal_ended(d) || strcmp(s3_app_id(), "calculator") || !dispatch(d, '7') ||
        !recovery_picture(d, "portal-calculator") || !dispatch(d, GO_HOME))
        return false;
    /* And while its page is in front: the page says so until a key. */
    if (!portal_start(d))
        return false;
    usb_model_event(1u << 12);
    portal_turns(d, 40);
    return s3_portal()->state == USB_FAILED && d->portal && recovery_picture(d, "portal-failed") &&
           dispatch(d, GO_HOME) && !d->portal && d->view == HOME && portal_ended(d);
}

static bool portal_voice(desktop_t *d)
{
    s3_select(d, SYSTEM);
    if (!dispatch(d, S3_KEY_ENTER) || !dispatch(d, 'm') || s3_voice()->state == VOICE_CLOSED)
        return false;
    for (uint32_t now = 0; s3_voice()->state == VOICE_SCAN && now < 100; ++now)
        s3_voice_step(now, 5);
    return dispatch(d, S3_KEY_TAB) && !d->music && portal_told(d, "portal-first") && !s3_play_scanning() &&
           dispatch(d, GO_HOME) && s3_voice()->state == VOICE_CLOSED && d->view == HOME;
}

static bool portal_shell(desktop_t *d)
{
    uint8_t home[S3_HOME_BYTES];
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home);
    bool polish = s3_preferences()->language[0] == 'p';
    if (!s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES))
        return false;
    s3_home_start(d, false);
    /* A setting from the page is the shell's too, and its next save keeps it. */
    uint8_t brightness = s3_preferences()->brightness;
    if (!d->shell || !s3_adjust(PREF_LIGHT, brightness > 1 ? -1 : 1))
        return false;
    uint8_t other = s3_preferences()->brightness;
    s3_home_changed();
    render(d, 0);
    shell_settings_t next = *s3_home_settings();
    next.clock_24 = !next.clock_24;
    if (other == brightness || next.brightness != other || !s3_home_change(&next) ||
        s3_preferences()->brightness != other || !s3_adjust(PREF_LIGHT, brightness > 1 ? 1 : -1))
        return false;
    s3_home_changed();
    render(d, 0);
    next.clock_24 = !next.clock_24;
    s3_home_change(&next);

    /* The USB drive and a large app, each with the reason in a dialog. */
    large_word = polish ? "kalkulator" : "calculator";
    if (!recovery_type(d, polish ? "pendrive" : "usb drive") || !dispatch(d, S3_KEY_ENTER) ||
        !dispatch(d, S3_KEY_ENTER) || s3_drive()->state != LINK_DRIVE_OFF || s3_drive_pending() ||
        blocks_lent() || !large_told(d, "portal-drive") || !dispatch(d, GO_HOME) || !d->shell)
        return false;
    host_instead = &large_app;
    bool ok = large_search(d) && d->refused == S3_APPS_PORTAL && large_told(d, "portal-large");
    host_instead = NULL;
    /* A small one opens from here too. */
    ok = ok && large_search(d) && !strcmp(s3_app_id(), "calculator") && dispatch(d, GO_HOME) && d->shell &&
         s3_portal()->state == USB_LISTEN;
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? home : NULL, had);
    s3_home_start(d, false);
    return ok && !d->shell;
}

static bool portal_preview(desktop_t *d)
{
    int64_t now = d->now;
    unsigned selection = d->selection;
    int motion = d->motion;
    d->motion = MOTION_IDLE;
    files_fixture(true);
#define STEP(ok) do { if (!(ok)) { fprintf(stderr, "Portal: %s\n", #ok); return false; } } while (0)
    /* Esc ends it from its own page. */
    STEP(portal_start(d) && dispatch(d, S3_KEY_ESC) && !d->portal && portal_ended(d) && dispatch(d, GO_HOME));
    STEP(portal_start(d) && dispatch(d, GO_HOME) && d->view == HOME && s3_portal_on());
    STEP(portal_again(d));
    STEP(portal_voice(d));
    STEP(portal_shell(d));
    STEP(portal_apps(d));
    STEP(portal_start(d) && dispatch(d, GO_HOME) && portal_cable(d));
#undef STEP
    s3_select(d, selection);
    d->motion = motion;
    d->now = now;
    return true;
}
