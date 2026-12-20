/* Additional host-only screenshots after the normal reference tour. */
#pragma once
#include "files_disk.h"
#include "silence.h"

static bool audio_preview(desktop_t *d, char **paths)
{
    files_fixture(true);
    if (!dispatch(d, 'm'))
        return false;
    unsigned now = 0;
    while (s3_voice()->state == VOICE_SCAN && now < 100)
        s3_voice_step(now++, 5);
    if (s3_voice()->state != VOICE_READY || !dispatch(d, 'R'))
        return false;
    while (s3_voice()->state == VOICE_STARTING && now < 500)
        s3_voice_step(now++, 5);
    if (s3_voice()->state != VOICE_RECORDING)
        return false;
    render(d, 0);
    if (!preview(paths[0], d, NULL) || !dispatch(d, S3_KEY_ENTER) || !s3_voice()->number)
        return false;
    render(d, 0);
    if (!preview(paths[1], d, NULL) || !os_make_folder("/music") ||
        !silent_file("/music/Próba 48 kHz.mp3", true, 12, 0) || !dispatch(d, S3_KEY_TAB))
        return false;
    for (unsigned i = 0; s3_play_scanning() && i < 100; ++i)
        s3_play_step();
    render(d, 0);
    return s3_play->count == 1 && s3_play->state == OS_PAUSED && preview(paths[2], d, NULL) &&
           dispatch(d, ' ') && !s3_play->count && dispatch(d, S3_KEY_ESC) && !d->music;
}
