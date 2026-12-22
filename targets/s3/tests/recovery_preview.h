/* After the reference tour: what a start after an error shows, and what
 * Settings asks of the runtime for a factory reset. The runtime's own part
 * needs the chip. Pictures go to the folder in S3_RECOVERY_FRAMES. */
#pragma once
#include "../crash.h"
#include <stdlib.h>

static bool recovery_picture(desktop_t *d, const char *name)
{
    char path[512];
    const char *folder = getenv("S3_RECOVERY_FRAMES");
    render(d, 0);
    compose(d, name);
    return !folder || (snprintf(path, sizeof path, "%s/%s-%s.rgb565", folder, name,
                                         s3_preferences()->language) < (int)sizeof path &&
                       preview(path, d, NULL));
}

/* Typed letter by letter, as in the tour. */
static bool recovery_type(desktop_t *d, const char *s)
{
    while (*s)
        if (!dispatch(d, *s++))
            return false;
    return true;
}

/* An error of `app`, as the start after it finds and keeps it. */
static bool recovery_crash(s3_crash_t *crash, const char *app)
{
    s3_crash_boot(1, 0x1a2b3c4d, (char[32]){"0.1.0-alpha.6"});
    s3_crash_app(app, "1.2.0");
    s3_fault_record(S3_CRASH_FAULT, 0x43001234, 0x8037abcd, 28, 0x10);
    s3_crash_boot(3, 0x1a2b3c4d, (char[32]){"0.1.0-alpha.6"});
    if (!s3_crash_take(crash))
        return false;
    s3_crash_keep(crash);
    return true;
}

static bool recovery_errors(desktop_t *d)
{
    /* No record, no row and no page. */
    s3_app_save(S3_SYSTEM_ID, "crash", NULL, 0);
    if (!dispatch(d, S3_KEY_ENTER) || d->view != SYSTEM ||
        dispatch(d, 'E') || d->crash || !dispatch(d, S3_KEY_ESC))
        return false;
    s3_crash_t crash;
    if (!recovery_crash(&crash, "snake"))
        return false;

    /* The small launcher: any key clears the message and does nothing else. */
    unsigned selection = d->selection;
    for (int i = 0; i < 2; ++i) {
        s3_home_stopped(d, i ? "" : crash.app);
        if (!d->stopped || d->view != HOME || !recovery_picture(d, i ? "system" : "app") ||
            !dispatch(d, S3_KEY_ENTER) || d->stopped || d->view != HOME || d->selection != selection)
            return false;
    }
    if (strcmp(s3_home_name("snake"), "Snake") && strcmp(s3_home_name("snake"), "Wąż"))
        return false;
    if (strcmp(s3_home_name("gone"), "gone") || strcmp(s3_home_name(""), "SumiOS"))
        return false;

    if (!dispatch(d, S3_KEY_ENTER) || !recovery_picture(d, "row") ||
        !dispatch(d, 'E') || !d->crash || !recovery_picture(d, "record") ||
        dispatch(d, 'T') || !dispatch(d, S3_KEY_ESC) || d->crash || d->view != SYSTEM ||
        !dispatch(d, 'e') || !dispatch(d, GO_HOME) || d->crash || d->view != HOME)
        return false;
    /* The name of an app that was removed since comes from the record itself. */
    if (!recovery_crash(&crash, "gone") || !dispatch(d, S3_KEY_ENTER) || !recovery_picture(d, "gone") || !prepared.name ||
        strcmp(prepared.name, "gone") || !dispatch(d, GO_HOME))
        return false;
    s3_app_save(S3_SYSTEM_ID, "crash", NULL, 0);
    return d->selection == selection;
}

/* The row Settings hid until the runtime could do it. The second choice
 * takes Enter twice within three seconds. */
static bool recovery_erase(desktop_t *d)
{
    uint8_t home[S3_HOME_BYTES];
    size_t had = s3_app_load(S3_SYSTEM_ID, S3_HOME_KEY, home, sizeof home);
    if (!s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, (uint8_t[]){1, 1, 1, 0, 0, 0}, S3_HOME_BYTES))
        return false;
    s3_home_start(d, false);
    s3_home_stopped(d, "snake");
    if (!d->shell || d->stopped || !recovery_picture(d, "shell") || !dispatch(d, S3_KEY_ENTER) ||
        d->view != HOME)
        return false;
    bool polish = s3_preferences()->language[0] == 'p';
    if (!recovery_type(d, polish ? "urzadzenie" : "this") || !dispatch(d, S3_KEY_ENTER))
        return false;
    for (int i = 0; i < 12; ++i) /* The last row. */
        dispatch(d, S3_KEY_DOWN);
    if (!recovery_picture(d, "device") || !dispatch(d, S3_KEY_ENTER) || !dispatch(d, S3_KEY_RIGHT) ||
        !dispatch(d, S3_KEY_ENTER) || d->erase || !dispatch(d, S3_KEY_ENTER) || !d->erase)
        return false;
    d->erase = false;

    /* The next start with what the reset leaves: the first start, until it
     * is done, and also after a restart in the middle. */
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, NULL, 0);
    s3_app_save(S3_SYSTEM_ID, S3_FRESH_KEY, "1", 1);
    for (int i = 0; i < 2; ++i) {
        s3_home_start(d, false);
        if (!d->shell || !s3_home_editing() || !recovery_picture(d, "first") ||
            !dispatch(d, S3_KEY_DOWN))
            return false;
    }
    /* G0 leaves it. Without the mark the small launcher starts, as before. */
    if (!dispatch(d, GO_HOME) || d->shell || !s3_app_load(S3_SYSTEM_ID, S3_FRESH_KEY, NULL, 0))
        return false;
    s3_app_save(S3_SYSTEM_ID, S3_FRESH_KEY, NULL, 0);
    s3_app_save(S3_SYSTEM_ID, S3_HOME_KEY, had ? home : NULL, had);
    s3_home_start(d, false);
    return !d->shell;
}

static bool recovery_preview(desktop_t *d)
{
    return recovery_errors(d) && recovery_erase(d);
}
