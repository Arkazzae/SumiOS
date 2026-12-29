/* After the shortcuts: screenshots of the real screens, through the real files
 * to the model of the card, with the turns of the runtime. */
#pragma once
#include "shortcut_preview.h"
#include "portal_preview.h"
#include "transfer_preview.h"
#include "../shot.h"
#include "shot/png.h"

static struct {
    size_t size;
    uint8_t bytes[40 * 1024];
} shot_want, shot_got;

static bool shot_keep(void *context, const void *data, size_t size)
{
    (void)context;
    if (size > sizeof shot_want.bytes - shot_want.size)
        return false;
    memcpy(shot_want.bytes + shot_want.size, data, size);
    shot_want.size += size;
    return true;
}

/* As the runtime does it: the key, its picture, then turns while the clock,
 * the battery and the stopwatch go on. The file must hold the picture without
 * what lies over it. */
static bool shot_taken(desktop_t *d, const char *name)
{
    static uint16_t bare[GFX_W * GFX_H];
    static shot_png_t png;
    files_fixture(true);
    model.disconnected = false;
    if (!short_press(d, 'p', OS_FN, OS_PRESS) || !d->shoot || short_press(d, 'p', 0, OS_RELEASE))
        return false;
    render(d, 0);
    s3_banner(d, NULL, "Over it", "and not in the file");
    d->layout_until = d->now + 1000;
    for (unsigned x = 0; x < GFX_W; x += 8) {
        static _Alignas(16) uint16_t strip[8 * GFX_ROWS];
        s3_bare_strip(d, x, 8, strip);
        for (unsigned i = 0; i < 8; ++i)
            for (unsigned y = 0; y < GFX_H; ++y)
                bare[y * GFX_W + x + i] = strip[i * GFX_ROWS + y];
    }
    shot_want.size = 0;
    bool ok = shot_png_begin(&png, GFX_W, GFX_H, shot_keep, NULL);
    for (unsigned y = 0; y < GFX_H; ++y)
        ok &= shot_png_row(&png, bare + y * GFX_W);
    ok = ok && shot_png_end(&png);
    int64_t now = d->now;
    int battery = d->battery;
    unsigned elapsed = d->elapsed;
    d->shoot = false;
    ok = ok && s3_shot_start(d);
    for (unsigned turn = 0; ok && s3_shot_busy() && turn < 1000; ++turn) {
        d->now += 5000;
        d->battery = (int)(turn % 90);
        d->elapsed += 5;
        s3_shot_step(d);
    }
    ok = ok && !s3_shot_busy() && !d->shoot && !strcmp(d->banner.title, s3_text(TEXT_CARD_SHOT_SAVED));
    char path[sizeof d->banner.line + 16];
    snprintf(path, sizeof path, "/screenshots/%s", d->banner.line);
    os_error_t before = s3_files_guest(true, OS_OK);
    os_file_t *f = ok ? os_open(path, OS_READ) : NULL;
    shot_got.size = f ? os_read(f, shot_got.bytes, sizeof shot_got.bytes) : 0;
    s3_files_release();
    s3_files_guest(false, before);
    ok = ok && shot_got.size == shot_want.size && !memcmp(shot_got.bytes, shot_want.bytes, shot_got.size);
    if (!ok)
        fprintf(stderr, "Shot of %s: %s, %s, %zu and %zu bytes\n", name, d->banner.title, d->banner.line,
                shot_got.size, shot_want.size);
    d->banner.until = d->layout_until = 0;
    d->now = now;
    d->battery = battery;
    d->elapsed = elapsed;
    render(d, 0);
    return ok;
}

static bool shot_refused(desktop_t *d, const char *name)
{
    bool ok = s3_private(d) && !s3_shot_start(d) && !s3_shot_busy() &&
              !strcmp(d->banner.line, s3_text(TEXT_CARD_SHOT_PRIVATE));
    d->banner.until = 0;
    if (!ok)
        fprintf(stderr, "Not private: %s\n", name);
    return ok;
}

/* In the place of the one of an image without the VPN (catalog/absent.c). */
static os_vpn_state_t shot_vpn;
void os_vpn_status(os_vpn_status_t *out)
{
    *out = (os_vpn_status_t){.state = strcmp(s3_app_id(), "vpn") ? OS_VPN_UNAVAILABLE : shot_vpn};
    if (out->state == OS_VPN_LOGIN)
        strcpy(out->login_url, "https://login.example.com/a/0123456789");
}

static bool shot_preview(desktop_t *d)
{
    int64_t now = d->now;
    unsigned selection = d->selection;
    card_model_t card = model;
#define STEP(ok) do { if (!(ok)) { fprintf(stderr, "Shot: %s\n", #ok); return false; } } while (0)
    /* The small launcher, its views, and the home screen with a page of it. */
    STEP(d->view == HOME && !d->shell && shot_taken(d, "the small launcher"));
    s3_select(d, SYSTEM);
    STEP(dispatch(d, S3_KEY_ENTER) && d->view == SYSTEM && shot_taken(d, "System"));
    STEP(dispatch(d, 'C') && dispatch(d, 'U') && s3_transfer()->state == LINK_LISTEN && !s3_private(d));
    const s3_transfer_link_t link = {.receive = preview_receive};
    preview_position = 0;
    for (unsigned i = 0; i < 2; ++i)
        s3_transfer_step((uint32_t)(d->now / 1000), &link);
    STEP(s3_transfer()->state == LINK_CONFIRM && shot_refused(d, "the code of a transfer"));
    STEP(dispatch(d, S3_KEY_ESC) && dispatch(d, S3_KEY_ESC) && s3_transfer()->state == LINK_CLOSED);
    STEP(dispatch(d, 'P') && d->portal && shot_refused(d, "the Portal"));
    STEP(dispatch(d, S3_KEY_ESC) && !d->portal && dispatch(d, GO_HOME) && d->view == HOME);
    portal_turns(d, 30); /* It lets go of the port in turns. */
    STEP(!s3_portal_pending());
    s3_select(d, STOPWATCH);
    STEP(dispatch(d, S3_KEY_ENTER) && dispatch(d, S3_KEY_ENTER) && d->running && shot_taken(d, "the stopwatch"));
    STEP(dispatch(d, S3_KEY_ENTER) && !d->running && dispatch(d, GO_HOME));
    s3_home_start(d, true);
    STEP(d->shell && shot_taken(d, "home"));
    STEP(settings_open(d, AT_DEVICE) && shot_taken(d, "Settings"));
    STEP(dispatch(d, GO_HOME));
    if (d->shell)
        dispatch(d, GO_HOME);

    /* An app that draws a part of its frame, then one with secrets. */
    host_instead = &short_app;
    s3_select(d, APPS);
    bool opened = dispatch(d, S3_KEY_ENTER) && d->view == APPS;
    host_instead = NULL;
    STEP(opened);
    d->held = false;
    render(d, 0);
    STEP(shot_taken(d, "an app") && s3_shows_frame());
    /* It closes meanwhile: the next picture is taken instead. */
    STEP(s3_shot_start(d));
    s3_shot_step(d);
    STEP(dispatch(d, GO_HOME) && d->view == HOME);
    s3_shot_step(d);
    STEP(!s3_shot_busy() && d->shoot);
    d->shoot = false;
    d->view = FILLING;
    STEP(shot_refused(d, "the form of an account"));
    d->view = HOME;
    int k = s3_apps_find("passwords");
    STEP(k >= 0);
    s3_select(d, APPS + (unsigned)k);
    STEP(dispatch(d, S3_KEY_ENTER) && !strcmp(s3_app_id(), "passwords") && shot_refused(d, "Passwords"));
    STEP(dispatch(d, GO_HOME) && d->view == HOME && !s3_private(d));
    k = s3_apps_find("vpn");
    STEP(k >= 0);
    s3_select(d, APPS + (unsigned)k);
    shot_vpn = OS_VPN_LOGIN;
    STEP(dispatch(d, S3_KEY_ENTER) && !strcmp(s3_app_id(), "vpn"));
    render(d, 0);
    STEP(shot_refused(d, "the address of the VPN"));
    shot_vpn = OS_VPN_CONNECTED;
    STEP(shot_taken(d, "the VPN"));
    shot_vpn = OS_VPN_UNAVAILABLE;
    STEP(dispatch(d, GO_HOME) && d->view == HOME && !s3_private(d));
#undef STEP
    s3_select(d, selection);
    model = card;
    d->now = now;
    return true;
}
