/* After the pictures of the Portal: every place that Settings has for what
 * the device says and does itself, by keys alone. The desktop, the shell, the
 * Portal and the transfer are the real ones; the runtime's part, the sensor
 * and the card's reader, is set here. */
#pragma once
#include "portal_preview.h"

/* Two seconds later, when what moves has come to rest. */
static bool settings_picture(desktop_t *d, const char *name)
{
    d->now += 2000000;
    return recovery_picture(d, name);
}

static bool settings_down(desktop_t *d, int n)
{
    while (n--)
        dispatch(d, S3_KEY_DOWN);
    return true;
}

/* From the first screen, where G0 would lead to the small launcher. Settings are the last tile, where the
 * launcher then stays, and the list ends on its last row. `up` counts
 * from there: the drive, the Portal, the update, the device. */
enum { AT_PORTAL = 1, AT_UPDATE, AT_DEVICE };
static bool settings_first = true; /* The launcher keeps its place over a new start. */
static bool settings_open(desktop_t *d, int up)
{
    bool ok = dispatch(d, S3_KEY_RIGHT) && (!settings_first || dispatch(d, S3_KEY_LEFT)) &&
              dispatch(d, S3_KEY_ENTER) && settings_down(d, 30);
    settings_first = false;
    while (up--)
        ok = ok && dispatch(d, S3_KEY_UP);
    return ok && d->view == HOME && d->shell;
}

/* The small launcher's own views are not among the home screen's apps. */
static bool settings_launcher(desktop_t *d)
{
    bool polish = s3_preferences()->language[0] == 'p';
    const char *const names[] = {polish ? "minutnik" : "timer", polish ? "stoper" : "stopwatch", "system"};
    for (unsigned i = 0; i < 3; ++i) {
        if (!recovery_type(d, names[i]) || !settings_picture(d, i == 1 ? "settings-search" : "settings-none"))
            return false;
        dispatch(d, S3_KEY_ENTER);
        if (d->view != HOME && d->view < APPS)
            return false;
        dispatch(d, GO_HOME);
        if (d->view != HOME || !d->shell)
            return false;
    }
    return dispatch(d, S3_KEY_RIGHT) && settings_picture(d, "settings-launcher") && dispatch(d, GO_HOME);
}

static bool settings_device(desktop_t *d)
{
    /* Battery, room, card, version, chip, screen, keyboard, motion, error. */
    if (!settings_open(d, AT_DEVICE) || !dispatch(d, S3_KEY_ENTER) || !settings_picture(d, "settings-device") ||
        !settings_down(d, 7) || !settings_picture(d, "settings-parts") || d->motion != MOTION_IDLE ||
        !dispatch(d, S3_KEY_ENTER) || d->motion != MOTION_LOADING ||
        !settings_picture(d, "settings-motion-start"))
        return false;
    d->motion = MOTION_READING;
    d->tilt = (os_tilt_t){.x = 12, .y = -87, .z = 1004};
    if (!settings_picture(d, "settings-motion"))
        return false;
    d->motion = MOTION_FAILED;
    if (!settings_picture(d, "settings-motion-failed") || !dispatch(d, S3_KEY_ESC) || d->motion != MOTION_IDLE)
        return false;
    /* G0 stops it too, and it can be started again. */
    if (!dispatch(d, S3_KEY_ENTER) || d->motion != MOTION_LOADING || !dispatch(d, GO_HOME) ||
        d->motion != MOTION_IDLE || !d->shell)
        return false;

    s3_app_save(S3_SYSTEM_ID, "crash", NULL, 0);
    if (!settings_open(d, AT_DEVICE) || !dispatch(d, S3_KEY_ENTER) || !settings_down(d, 8) ||
        !settings_picture(d, "settings-no-error"))
        return false;
    dispatch(d, S3_KEY_ENTER);
    s3_crash_t crash;
    if (s3_home_error() || !recovery_crash(&crash, "snake") || !settings_picture(d, "settings-error-row") ||
        !dispatch(d, S3_KEY_ENTER) || !s3_home_error() || !settings_picture(d, "settings-error") ||
        !dispatch(d, S3_KEY_ESC) || s3_home_error())
        return false;
    s3_app_save(S3_SYSTEM_ID, "crash", NULL, 0);
    return dispatch(d, GO_HOME);
}

static bool settings_update(desktop_t *d)
{
    static const struct {
        enum card_status card;
        const char *picture;
    } ends[] = {
        {CARD_UNAVAILABLE, "settings-update-no-card"}, {CARD_FORMAT, "settings-update-format"},
        {CARD_NO_NATIVE, "settings-update-no-file"},   {CARD_REJECTED, "settings-update-invalid"},
        {CARD_STORAGE, "settings-update-flash"},
    };
    int battery = d->battery;
    if (!settings_open(d, AT_UPDATE) || !dispatch(d, S3_KEY_ENTER) || d->card != CARD_CLOSED ||
        !settings_picture(d, "settings-update"))
        return false;
    for (unsigned i = 0; i < sizeof ends / sizeof *ends; ++i) {
        if (!dispatch(d, S3_KEY_ENTER) || d->card != CARD_BUSY || d->package != S3_CARD_NATIVE || d->installing ||
            (!i && !settings_picture(d, "settings-update-looking")))
            return false;
        d->card = ends[i].card;
        if (!settings_picture(d, ends[i].picture))
            return false;
    }
    /* Going back while the card is read stops the reader. */
    if (!dispatch(d, S3_KEY_ENTER) || d->card != CARD_BUSY || !dispatch(d, S3_KEY_ESC) || d->card != CARD_CLOSED ||
        !dispatch(d, S3_KEY_ENTER) || !dispatch(d, S3_KEY_ENTER) || d->card != CARD_BUSY)
        return false;
    memcpy(d->checked, "1.2.3-rc.7", sizeof "1.2.3-rc.7");
    d->card = CARD_APPROVE;
    d->battery = 19;
    if (!settings_picture(d, "settings-update-found") || !dispatch(d, S3_KEY_ENTER) || d->card != CARD_POWER ||
        d->installing || !settings_picture(d, "settings-update-battery"))
        return false;
    d->battery = 65;
    if (!dispatch(d, S3_KEY_ENTER) || d->card != CARD_BUSY)
        return false;
    d->card = CARD_APPROVE;
    render(d, 0);
    if (!dispatch(d, S3_KEY_ENTER) || d->card != CARD_BUSY || !d->installing)
        return false;
    d->progress = 12;
    /* Esc stops what is being written and says so. */
    if (!settings_picture(d, "settings-update-installing") || !dispatch(d, S3_KEY_ESC) || d->installing ||
        d->card != CARD_CLOSED || !settings_picture(d, "settings-update-stopped"))
        return false;
    d->card = CARD_STAGED;
    bool ok = settings_picture(d, "settings-update-restart");
    d->card = CARD_CLOSED;
    d->battery = battery;
    return ok && dispatch(d, GO_HOME) && d->shell;
}

static bool settings_portal(desktop_t *d)
{
    usb_model_init();
    if (!settings_open(d, AT_PORTAL) || !settings_picture(d, "settings-rows") || !dispatch(d, S3_KEY_ENTER) ||
        !settings_picture(d, "settings-portal") || !dispatch(d, S3_KEY_ENTER) || !d->portal || !s3_portal_on() ||
        !portal_link(d) || !settings_picture(d, "settings-portal-code"))
        return false;
    /* Esc ends it and is back on its row. */
    if (!dispatch(d, S3_KEY_ESC) || d->portal || d->view != HOME || !d->shell || !portal_ended(d) ||
        !settings_picture(d, "settings-portal") || !dispatch(d, S3_KEY_ENTER) || !d->portal || !portal_link(d))
        return false;
    /* G0 lets it go on, and the row has the same page and code. */
    char code[sizeof s3_portal()->code];
    memcpy(code, s3_portal()->code, sizeof code);
    if (!dispatch(d, GO_HOME) || d->portal || !s3_portal_on() || d->view != HOME || !d->shell ||
        !settings_open(d, AT_PORTAL) || !settings_picture(d, "settings-portal-on") || !dispatch(d, S3_KEY_ENTER) ||
        !dispatch(d, S3_KEY_ENTER) || !d->portal || memcmp(code, s3_portal()->code, sizeof code) ||
        !dispatch(d, GO_HOME))
        return false;
    /* A transfer and a look at the card wait for its end, and say so. */
    if (!settings_open(d, AT_PORTAL) || !dispatch(d, S3_KEY_ENTER) || !dispatch(d, S3_KEY_DOWN) ||
        !dispatch(d, S3_KEY_ENTER) || s3_transfer()->state != LINK_CLOSED || d->view != HOME ||
        !settings_picture(d, "settings-portal-first") || !dispatch(d, S3_KEY_ENTER) ||
        !dispatch(d, GO_HOME) || !settings_open(d, AT_UPDATE) || !dispatch(d, S3_KEY_ENTER) || !dispatch(d, S3_KEY_ENTER) ||
        d->card != CARD_CLOSED || !settings_picture(d, "settings-update-first") || !dispatch(d, S3_KEY_ENTER) ||
        !dispatch(d, GO_HOME))
        return false;
    s3_portal_close();
    if (!portal_ended(d))
        return false;

    /* One file from a script, left with Esc and with G0. */
    if (!settings_open(d, AT_PORTAL) || !dispatch(d, S3_KEY_ENTER) || !dispatch(d, S3_KEY_DOWN) ||
        !dispatch(d, S3_KEY_ENTER) || s3_transfer()->state != LINK_LISTEN ||
        !settings_picture(d, "settings-script") || !dispatch(d, S3_KEY_ESC) ||
        s3_transfer()->state != LINK_CLOSED || d->view != HOME || !d->shell ||
        !settings_picture(d, "settings-script-row") || !dispatch(d, S3_KEY_ENTER) ||
        s3_transfer()->state != LINK_LISTEN || !dispatch(d, GO_HOME) || s3_transfer()->state != LINK_CLOSED)
        return false;
    return d->view == HOME && d->shell;
}

static bool settings_preview(desktop_t *d)
{
    uint8_t record[S3_HOME_BYTES];
    unsigned selection = d->selection;
    int motion = d->motion;
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, record, sizeof record);
    if (!s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES))
        return false;
    files_fixture(true);
    d->motion = MOTION_IDLE;
    d->mhz = 240;
    s3_home_start(d, false);
#define STEP(ok) do { if (!(ok)) { fprintf(stderr, "Settings: %s\n", #ok); return false; } } while (0)
    STEP(d->shell && settings_launcher(d));
    STEP(settings_device(d));
    STEP(settings_update(d));
    STEP(settings_portal(d));
#undef STEP
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? record : NULL, had);
    s3_home_start(d, false);
    s3_select(d, selection);
    d->motion = motion;
    return !d->shell;
}
