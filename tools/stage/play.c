/* The player of the stage: the system's own state machine, with a pretend network and card. It
 * catches up with the time of the stage whenever it is asked something. */
#include <stdio.h>
#include <string.h>

#include "player/machine.h"
#include "player/tracks.h"
#include "stage/internal.h"
#include "stage/stage.h"

#define CONNECT_US (400 * 1000LL) /* A stream's answer, or the wait before it fails. */
#define OPEN_US    (20 * 1000LL)  /* A file. */
#define FILE_US    (STAGE_FILE_SECONDS * 1000000LL)

static player_t machine;
static player_tracks_t tracks;
static const os_app_t *owner;
static bool network = true;
static bool compact;
static char says[OS_SAYS_MAX + 1];
static player_event_t pending; /* What the open source says next, at `pending_at`. */
static int64_t pending_at = INT64_MAX, heard, heard_at, caught_up;

static bool live(void)
{
    return machine.live >> machine.track & 1;
}

static void listen(int64_t t)
{
    if (machine.state == OS_PLAYING)
        heard += t - heard_at;
    heard_at = t;
}

static void answer(player_event_t event, int64_t at)
{
    pending = event;
    pending_at = at;
}

static void carry(unsigned todo, int64_t t)
{
    if (todo & PLAYER_DO_CLOSE)
        pending_at = INT64_MAX;
    if (todo & PLAYER_DO_OPEN) {
        *says = 0;
        heard = live() ? 0 : machine.seek * 1000000LL;
        if (!live())
            answer(PLAYER_BUFFERED, t + OPEN_US);
        else
            answer(network ? PLAYER_BUFFERED : PLAYER_LOST, t + CONNECT_US);
    }
    if (todo & PLAYER_DO_SEEK) {
        heard = machine.seek * 1000000LL < FILE_US ? machine.seek * 1000000LL : FILE_US;
        answer(PLAYER_BUFFERED, t + OPEN_US);
    }
}

static void send(player_event_t event, int32_t value, int64_t t)
{
    listen(t);
    carry(player_event(&machine, event, value, t), t);
}

/* Everything that happened until `t`, each at its own time. */
static void catch_up(int64_t t)
{
    for (;;) {
        int64_t end =
            machine.state == OS_PLAYING && !live() ? heard_at + FILE_US - heard : INT64_MAX;
        int64_t next = machine.due < pending_at ? machine.due : pending_at;
        next = end < next ? end : next;
        if (next > t)
            break;
        next = next > caught_up ? next : caught_up;
        if (next == end) {
            send(PLAYER_ENDED, 0, next);
        } else if (next == pending_at) {
            pending_at = INT64_MAX;
            send(pending, 0, next);
        } else {
            send(PLAYER_TICK, 0, next);
        }
        caught_up = next;
    }
    listen(t);
    caught_up = t > caught_up ? t : caught_up;
}

static bool mine(void)
{
    catch_up(stage_now());
    return owner && owner == stage_package();
}

bool os_play(const os_track_t *list, int count, int first)
{
    catch_up(stage_now());
    stage_require(stage_app(), "only an open app can play");
    if (first < 0 || first >= count || stage_large() || !player_tracks_copy(&tracks, list, count))
        return false;
    compact = false;
    owner = stage_package();
    pending_at = INT64_MAX;
    carry(player_start(&machine, count, tracks.live, first, stage_now()), stage_now());
    return true;
}

bool os_play_compact(const os_track_t *list, int count, int first)
{
    if (!os_play(list, count, first))
        return false;
    compact = true;
    return true;
}

bool stage_compact(void)
{
    return compact;
}

static void fill(os_playing_t *out)
{
    *out = (os_playing_t){.state = machine.state,
                          .why = machine.why,
                          .track = machine.track,
                          .live = live(),
                          .seconds = (uint32_t)(heard / 1000000),
                          .length = live() ? 0 : STAGE_FILE_SECONDS};
    memcpy(out->says, says, sizeof says);
}

bool os_playing(os_playing_t *out)
{
    if (!mine())
        return false;
    fill(out);
    return true;
}

void os_pause(bool pause)
{
    if (mine())
        send(pause ? PLAYER_PAUSE : PLAYER_RESUME, 0, stage_now());
}

void os_step(int by)
{
    if (mine())
        send(PLAYER_STEP, by, stage_now());
}

void os_play_seek(uint32_t seconds)
{
    if (mine())
        send(PLAYER_SEEK, seconds < INT32_MAX ? (int32_t)seconds : INT32_MAX, stage_now());
}

void os_stop(void)
{
    if (!mine())
        return;
    send(PLAYER_STOP, 0, stage_now());
    owner = NULL;
}

void stage_network(bool up)
{
    catch_up(stage_now());
    network = up;
    if (!up && machine.open && live())
        send(PLAYER_LOST, 0, stage_now());
}

void stage_says(const char *text)
{
    catch_up(stage_now());
    snprintf(says, sizeof says, "%s", text);
}

int stage_tracks(const os_track_t **list)
{
    catch_up(stage_now());
    *list = tracks.list;
    return owner ? tracks.count : 0;
}

bool stage_playing(os_playing_t *out)
{
    catch_up(stage_now());
    if (owner)
        fill(out);
    return owner;
}

void stage_play_forget(void)
{
    machine = (player_t){0};
    owner = NULL;
    pending_at = INT64_MAX;
    network = true;
    *says = 0;
}
