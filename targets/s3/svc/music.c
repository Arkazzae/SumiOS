/* The release's music_command (components/system/src/direct/network.c)
 * and the play_* calls it makes (components/system/include/system/play.h)
 * on the native player. Nami's paired browser plays a Subsonic album
 * through it: the list belongs to "nami", with the smaller ring as in
 * the release, and its streams come from the network source in play.c
 * once svc_play_start has run. */
#include <string.h>
#include "direct.h"
#include "system/play.h"
#include "../playback.h"

_Static_assert(sizeof((play_facts_t){0}.title) == sizeof((live_play_t){0}.title) &&
                   sizeof((play_facts_t){0}.says) == sizeof((live_play_t){0}.says) &&
                   sizeof((play_facts_t){0}.owner) == sizeof((live_play_t){0}.owner),
               "the release's facts and the native ones hold the same texts");

bool play_nami(const os_track_t *tracks, int count, int first)
{
    return s3_play_list(tracks, count, first, true, "nami");
}

/* As the release: copied only when they changed since `out` was filled. */
bool play_facts(play_facts_t *out)
{
    const live_play_t *l = s3_play;
    play_facts_t f;
    memset(&f, 0, sizeof f); /* padding too, for the comparison */
    f.version = out->version;
    f.state = l->state;
    f.why = l->why;
    f.track = l->track;
    f.count = l->count;
    f.live = l->live;
    f.colour = l->colour;
    f.seconds = l->seconds;
    f.length = l->length;
    f.picture = l->picture;
    memcpy(f.title, l->title, sizeof f.title);
    memcpy(f.line, l->line, sizeof f.line);
    memcpy(f.says, l->says, sizeof f.says);
    memcpy(f.owner, l->owner, sizeof f.owner);
    if (out->version && !memcmp(&f, out, sizeof f))
        return false;
    f.version = out->version + 1;
    *out = f;
    return true;
}

void play_pause(bool pause)
{
    s3_play_pause(pause);
}

void play_step(int by)
{
    s3_play_move(by);
}

void play_stop(void)
{
    s3_play_stop();
}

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
