/* After the reference tour: the start of an image without the small launcher,
 * as runtime.c does it, and G0 there. `path` gets the first picture. */
#pragma once
#include "settings_preview.h"

static bool start_with(desktop_t *d, const void *record, size_t size)
{
    d->shell = false;
    if (!s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, record, size))
        return false;
    s3_home_start(d, false);
    return d->shell && !d->unsaved;
}

/* On the home screen, with this record in the store. G0 stays there. */
static bool start_home(desktop_t *d, const uint8_t *want)
{
    uint8_t v[S3_HOME_BYTES];
    for (int i = 0; i < 2; ++i) {
        if (!d->shell || s3_home_editing() || !s3_home_settings() ||
            s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, v, sizeof v) != sizeof v || memcmp(v, want, sizeof v) ||
            !dispatch(d, GO_HOME))
            return false;
    }
    /* Letters search there. */
    return recovery_type(d, "qr") && dispatch(d, S3_KEY_ENTER) && !strcmp(s3_app_id(), "qr") &&
           dispatch(d, GO_HOME) && d->shell && d->view == HOME && !*s3_app_id();
}

/* Find an app from the launcher. Esc comes back to the same tile, so Enter
 * alone opens it again. G0 leaves the launcher as well as the app. */
static bool start_back(desktop_t *d, const char *name)
{
    if (!dispatch(d, S3_KEY_RIGHT) || !recovery_type(d, name) || !dispatch(d, S3_KEY_ENTER) ||
        strcmp(s3_app_id(), name) || !dispatch(d, S3_KEY_ESC) || *s3_app_id())
        return false;
    render(d, 0);
    compose(d, "the selected tile after Esc");
    return dispatch(d, S3_KEY_ENTER) && !strcmp(s3_app_id(), name) &&
           dispatch(d, GO_HOME) && !*s3_app_id() && dispatch(d, S3_KEY_ENTER) &&
           !*s3_app_id() && dispatch(d, S3_KEY_ESC);
}

static bool start_preview(desktop_t *d, const char *path)
{
    static const uint8_t first[] = {1, 1, 1, 0, 0, 0}, small[] = {0, 1, 0, 1, 1, 0}, kept[] = {1, 1, 0, 1, 1, 0},
                         halfway[] = {1, 0, 1, 0, 0, 0}, wrong[] = {1, 1, 1, 99, 0, 0};
    uint8_t record[S3_HOME_BYTES];
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, record, sizeof record);
    unsigned selection = d->selection;
    d->no_launcher = true;
    /* A device at its first start has no notifications, so no bell. */
    inbox_clear(s3_notify_inbox());
#define STEP(ok) do { if (!(ok)) { fprintf(stderr, "Start: %s\n", #ok); return false; } } while (0)
    STEP(start_with(d, NULL, 0) && s3_home_editing() && !s3_home_settings());
    render(d, 0);
    STEP(preview(path, d, NULL));
    uint32_t crc = s3_frame_crc(shown);
    /* G0 goes back to its beginning, from there and from the next step. */
    for (int i = 0; i < 2; ++i) {
        STEP(!i || dispatch(d, S3_KEY_ENTER));
        STEP(dispatch(d, GO_HOME) && d->shell && s3_home_editing());
        render(d, 0);
        compose(d, "start again");
        STEP(s3_frame_crc(shown) == crc);
    }
    /* A restart in the middle of it. */
    STEP(start_with(d, halfway, sizeof halfway) && s3_home_editing() && !s3_home_settings());
    STEP(start_with(d, first, sizeof first) && start_home(d, first));
    STEP(start_back(d, "level"));
    STEP(start_back(d, "snake")); /* In Games. */
    /* Somebody left for the small launcher with an older system. */
    STEP(start_with(d, small, sizeof small) && start_home(d, kept));
    /* Damaged: a look that does not exist, a short record and a long one. */
    STEP(start_with(d, wrong, sizeof wrong) && start_home(d, first));
    STEP(start_with(d, first, sizeof first - 1) && start_home(d, first));
    STEP(start_with(d, (uint8_t[9]){1, 1, 1}, 9) && start_home(d, first));
    d->no_launcher = false;
    STEP(!start_with(d, wrong, sizeof wrong) && !d->shell);
#undef STEP
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? record : NULL, had);
    s3_home_start(d, false);
    s3_select(d, selection);
    return !d->shell;
}
