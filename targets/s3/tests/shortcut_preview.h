/* After the other pictures: the banner over an app and over the shell, and
 * the shortcuts of the system in front of everything that takes keys. The
 * runtime's own part needs the chip. */
#pragma once
#include "large_preview.h"
#include "../banner.h"

static struct {
    unsigned keys, draws;
    os_key_t last;
} short_seen;

static void short_open(void *app, int64_t now)
{
    (void)app, (void)now;
}

static bool short_key(void *app, const os_key_t *key, int64_t now)
{
    (void)app, (void)now;
    ++short_seen.keys;
    short_seen.last = *key;
    return key->code != OS_KEY_ESC;
}

static void short_close(void *app)
{
    (void)app;
}

/* Only a corner of the frame, as an app that draws what has changed. */
static int64_t short_draw(void *app, gfx_surface_t *s, int64_t now)
{
    (void)app, (void)now;
    gfx_rect(s, short_seen.draws * 20 % 240, 0, 20, 135, (gfx_ink_t){(uint16_t)(0x1234 + short_seen.draws * 99), 255});
    ++short_seen.draws;
    return OS_NEVER;
}

static const os_app_t short_app = {SUMIOS_API, 64, short_open, short_close, short_key, short_draw};

static bool short_press(desktop_t *d, unsigned code, unsigned held, os_key_kind_t kind)
{
    return dispatch_event(d, &(os_key_t){.code = (uint16_t)code, .held = (uint8_t)held, .kind = kind});
}

/* Whether the prepared picture has the sheet, and nothing else changed. */
static bool short_sheet(desktop_t *d)
{
    static uint16_t bare[GFX_W * GFX_H], with[GFX_W * GFX_H], frame[GFX_W * PIXEL_ROWS];
    int64_t until = d->banner.until;
    memcpy(frame, pixels, sizeof frame);
    d->banner.until = 0;
    by_strips(d, bare, s3_strip_piece(), false, 0xa5);
    d->banner.until = until;
    by_strips(d, with, s3_strip_piece(), false, 0x5a);
    unsigned changed = 0;
    for (unsigned i = 0; i < GFX_W * GFX_H; ++i) {
        unsigned x = i % GFX_W, y = i / GFX_W;
        if (bare[i] == with[i])
            continue;
        ++changed;
        if (x < 8 || x >= 232 || y < 6 || y >= 52)
            return false;
    }
    return changed > 1000 && !memcmp(frame, pixels, sizeof frame);
}

static bool short_banner(desktop_t *d)
{
    render(d, 0);
    int64_t due = d->next_draw;
    s3_banner(d, gfx_icon_camera.data, "Title", "And a line");
    render(d, 0);
    if (d->next_draw != (due < d->banner.until ? due : d->banner.until) || !short_sheet(d))
        return false;
    d->now += 3999999;
    render(d, 0);
    if (d->next_draw > d->banner.until || !short_sheet(d))
        return false;
    /* The badge hides it and asks for the picture that brings it back. */
    d->banner.until += 2000000;
    d->layout_until = d->now + 1000000;
    render(d, 0);
    if (d->next_draw > d->layout_until || short_sheet(d))
        return false;
    d->now = d->layout_until;
    render(d, 0);
    if (d->layout_until || d->next_draw > d->banner.until || !short_sheet(d))
        return false;
    d->now = d->banner.until;
    render(d, 0);
    bool gone = !short_sheet(d) && d->next_draw > d->now;
    compose(d, "after a banner");
    return gone;
}

/* `code` is a letter with Shift as the keymap gives it. */
static bool short_taken(desktop_t *d, unsigned code, unsigned held)
{
    unsigned keys = short_seen.keys;
    d->shoot = false;
    /* Fn is up before the letter is. */
    return short_press(d, code, held, OS_PRESS) && d->shoot && !short_press(d, code, held, OS_REPEAT) &&
           !short_press(d, code, 0, OS_REPEAT) && !short_press(d, code, 0, OS_RELEASE) && short_seen.keys == keys;
}

static bool short_passed(desktop_t *d, unsigned code, unsigned held)
{
    d->shoot = false;
    for (int kind = OS_PRESS; kind <= OS_RELEASE; ++kind) {
        unsigned keys = short_seen.keys;
        if (kind == OS_REPEAT)
            kind = OS_RELEASE;
        short_press(d, code, held, (os_key_kind_t)kind);
        if (short_seen.keys != keys + 1 || short_seen.last.code != code || short_seen.last.held != held ||
            short_seen.last.kind != (os_key_kind_t)kind || d->shoot)
            return false;
    }
    return true;
}

static bool shortcut_preview(desktop_t *d)
{
    int64_t now = d->now;
    unsigned selection = d->selection;
#define STEP(ok) do { if (!(ok)) { fprintf(stderr, "Shortcuts: %s\n", #ok); return false; } } while (0)
    STEP(d->view == HOME && short_banner(d));
    STEP(short_taken(d, 'p', OS_FN)); /* The small launcher. */
    s3_home_start(d, true);
    STEP(d->shell && short_banner(d) && short_taken(d, 'P', OS_FN | OS_SHIFT));
    STEP(dispatch(d, GO_HOME));
    if (d->shell)
        dispatch(d, GO_HOME);
    host_instead = &short_app;
    s3_select(d, APPS);
    bool opened = dispatch(d, S3_KEY_ENTER) && d->view == APPS;
    host_instead = NULL;
    STEP(opened);
    d->held = false;
    render(d, 0);
    compose(d, "an app that draws a part");
    /* This one never asks for a picture itself: only the sheet does. */
    STEP(d->next_draw == OS_NEVER && short_banner(d) && d->next_draw == OS_NEVER);
    STEP(short_taken(d, 'p', OS_FN) && short_taken(d, 'P', OS_FN | OS_SHIFT));
    STEP(short_passed(d, 'p', 0) && short_passed(d, 'p', OS_FN | OS_CTRL) && short_passed(d, 'p', OS_FN | OS_ALT) &&
         short_passed(d, 'p', OS_FN | OS_OPT) && short_passed(d, 'q', OS_FN) && short_passed(d, '1', OS_FN));
    /* A release that was lost does not keep the letter from the app. */
    STEP(short_press(d, 'p', OS_FN, OS_PRESS) && short_passed(d, 'p', 0));
    /* Another key meanwhile is the app's. */
    STEP(short_press(d, 'p', OS_FN, OS_PRESS) && short_passed(d, 'x', OS_FN) && !short_press(d, 'p', 0, OS_RELEASE) &&
         short_passed(d, 'p', 0));
    /* A message over the app waits for a key. This one is not for it. */
    d->audio_error = AUDIO_FAILED;
    STEP(short_taken(d, 'p', OS_FN) && d->audio_error == AUDIO_FAILED);
    d->audio_error = AUDIO_OK;
    /* The app closes under the sheet. The next screen takes it away in time. */
    s3_banner(d, NULL, "Title", NULL);
    render(d, 0);
    STEP(d->next_draw == d->banner.until && short_sheet(d));
    STEP(dispatch(d, S3_KEY_ESC) && d->view == HOME);
    render(d, 0);
    STEP(d->next_draw <= d->banner.until && short_sheet(d));
    d->now = d->banner.until;
    render(d, 0);
    STEP(!short_sheet(d));
#undef STEP
    d->shoot = false;
    d->now = now;
    s3_select(d, selection);
    return true;
}
