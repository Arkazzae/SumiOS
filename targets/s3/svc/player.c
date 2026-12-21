/* The release's play_* calls (components/system/include/system/play.h) on
 * the native player. Nami's paired browser plays a Subsonic album through
 * them: the list belongs to "nami", with the smaller ring as in the
 * release, and its streams come from the network source in play.c once
 * svc_play_start has run. music.c has the job layer's side. */
#include <string.h>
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
