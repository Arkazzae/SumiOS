/* The player of os_play is not on the device yet. Until it is, every list is refused. */
#include "cardos/play.h"

bool os_play(const os_track_t *tracks, int count, int first)
{
    (void)tracks;
    (void)count;
    (void)first;
    return false;
}

bool os_playing(os_playing_t *out)
{
    (void)out;
    return false;
}

void os_pause(bool pause)
{
    (void)pause;
}

void os_step(int by)
{
    (void)by;
}

void os_play_seek(uint32_t seconds)
{
    (void)seconds;
}

void os_stop(void)
{
}
