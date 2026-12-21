/* After the reference tour: what a start after an error shows. The runtime's own part
 * needs the chip. Pictures go to the folder in S3_RECOVERY_FRAMES. */
#pragma once
#include "../crash.h"
#include <stdlib.h>

static bool recovery_picture(desktop_t *d, const char *name)
{
    char path[512];
    const char *folder = getenv("S3_RECOVERY_FRAMES");
    render(d, 0);
    return !folder || (snprintf(path, sizeof path, "%s/%s-%s.rgb565", folder, name,
                                         s3_preferences()->language) < (int)sizeof path &&
                       preview(path, d, NULL));
}

static bool recovery_errors(desktop_t *d)
{
    /* No record, no row and no page. */
    s3_app_save(S3_SYSTEM_ID, "crash", NULL, 0);
    if (!dispatch(d, S3_KEY_ENTER) || d->view != SYSTEM ||
        dispatch(d, 'E') || d->crash || !dispatch(d, S3_KEY_ESC))
        return false;
    s3_crash_boot(1, 0x1a2b3c4d, (char[32]){"0.1.0-alpha.6"});
    s3_crash_app("snake", "1.2.0");
    s3_fault_record(S3_CRASH_FAULT, 0x43001234, 0x8037abcd, 28, 0x10);
    s3_crash_boot(3, 0x1a2b3c4d, (char[32]){"0.1.0-alpha.6"});
    s3_crash_t crash;
    if (!s3_crash_take(&crash))
        return false;
    s3_crash_keep(&crash);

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
    s3_app_save(S3_SYSTEM_ID, "crash", NULL, 0);
    return d->selection == selection;
}

static bool recovery_preview(desktop_t *d)
{
    return recovery_errors(d);
}
