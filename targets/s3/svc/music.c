/* The release's music_command (components/system/src/direct/network.c):
 * what Nami's paired browser asks of the player, through the play_* calls
 * of player.c. */
#include "direct.h"
#include "system/play.h"

int music_command(const char *action, const os_track_t *tracks, int count, int first, direct_t *d)
{
    if (tracks)
        return play_nami(tracks, count, first) ? 0 : OS_FAILED_REQUEST;
    play_facts_t state = {0};
    play_facts(&state);
    if (!eq(state.owner, "nami"))
        return eq(action, "state") ? 0 : OS_CHANGED;
    if (eq(action, "state")) {
        clip(state.title, sizeof state.title, state.title, false);
        put(d, "%u\t%u\t%u\t%u\t%s", state.state, state.track, (unsigned)state.seconds,
            (unsigned)state.length, state.title);
    } else if (eq(action, "stop"))
        play_stop();
    else if (eq(action, "prev") || eq(action, "next"))
        play_step(eq(action, "next") ? 1 : -1);
    else
        play_pause(eq(action, "pause"));
    return 0;
}
