#include "player/machine.h"

#define NEVER INT64_MAX

static bool live(const player_t *p)
{
    return p->live >> p->track & 1;
}

static int64_t later(int64_t a, int64_t b)
{
    return a > b ? a : b;
}

static unsigned close(player_t *p)
{
    bool was = p->open;
    p->open = p->ready = false;
    return was ? PLAYER_DO_CLOSE : 0;
}

/* Opens at `at`, but a stream never sooner than PLAYER_GAP_US after the last one. */
static unsigned begin(player_t *p, int64_t at, int64_t now)
{
    unsigned todo = close(p);
    p->state = OS_STARTING;
    p->why = OS_PLAY_FINE;
    p->moves = 0;
    p->due = live(p) ? later(at, p->opened + PLAYER_GAP_US) : at;
    if (p->due > now)
        return todo;
    p->open = true;
    p->due = now + PLAYER_START_US;
    if (live(p))
        p->opened = now;
    return todo | PLAYER_DO_OPEN;
}

static unsigned give_up(player_t *p, os_play_why_t why)
{
    p->state = OS_BROKEN;
    p->why = (uint8_t)why;
    p->due = NEVER;
    return close(p);
}

static unsigned go_to(player_t *p, int track, int64_t at, int64_t now)
{
    p->track = (uint8_t)track;
    p->seek = 0;
    p->losses = 0;
    return begin(p, at, now);
}

/* A stream waits longer after each loss in a row. Only a connection that lasted counts as a
 * success, so a server that accepts and drops at once is not asked again sooner and sooner. */
static unsigned lost(player_t *p, int64_t now)
{
    if (now - p->opened >= PLAYER_STEADY_US)
        p->losses = 0;
    if (p->losses >= PLAYER_TRIES)
        return give_up(p, OS_PLAY_NO_NETWORK);
    int64_t wait = PLAYER_RETRY_US << p->losses++;
    p->state = OS_WAITING;
    p->why = OS_PLAY_NO_NETWORK;
    p->due = now + (wait < PLAYER_RETRY_MAX_US ? wait : PLAYER_RETRY_MAX_US);
    return close(p);
}

static unsigned silent(player_t *p)
{
    p->state = OS_SILENT;
    p->due = NEVER;
    return close(p);
}

/* A file that cannot be played is skipped. Only a file that played to its end counts as played:
 * one that is not MP3 also fills the buffer first. After the last file the list ends, unless none
 * has played yet, and it gives up when every one of them has failed in a row. */
static unsigned bad(player_t *p, os_play_why_t why, int64_t now)
{
    if (live(p) || ++p->broken >= p->count)
        return give_up(p, why);
    if (p->track + 1 == p->count && p->played)
        return silent(p);
    return go_to(p, (p->track + 1) % p->count, now, now);
}

static unsigned ended(player_t *p, int64_t now)
{
    if (live(p))
        return lost(p, now);
    p->broken = 0;
    p->played = true;
    if (p->track + 1 < p->count)
        return go_to(p, p->track + 1, now, now);
    return silent(p);
}

static unsigned pause(player_t *p, int64_t now)
{
    if (p->state != OS_STARTING && p->state != OS_PLAYING && p->state != OS_WAITING)
        return 0;
    p->ready = p->state == OS_PLAYING;
    p->state = OS_PAUSED;
    p->why = OS_PLAY_FINE;
    p->due = p->open && live(p) ? now + PLAYER_HOLD_US : NEVER;
    return 0;
}

static unsigned resume(player_t *p, int64_t now)
{
    if (p->state == OS_PAUSED && p->open) {
        p->state = p->ready ? OS_PLAYING : OS_STARTING;
        p->due = p->ready ? NEVER : now + PLAYER_START_US;
        return 0;
    }
    if (p->state != OS_PAUSED && p->state != OS_SILENT && p->state != OS_BROKEN)
        return 0;
    if (p->state != OS_PAUSED)
        p->seek = 0;
    p->losses = p->broken = 0;
    p->played = false;
    return begin(p, now, now);
}

static unsigned seek(player_t *p, int32_t seconds, int64_t now)
{
    if (live(p) || p->state == OS_SILENT || p->state == OS_BROKEN)
        return 0;
    p->seek = seconds > 0 ? (uint32_t)seconds : 0;
    if (!p->open)
        return 0;
    p->ready = false;
    if (p->state == OS_PLAYING) {
        p->state = OS_STARTING;
        p->due = now + PLAYER_START_US;
    }
    return PLAYER_DO_SEEK;
}

static unsigned tick(player_t *p, int64_t now)
{
    if (now < p->due)
        return 0;
    switch (p->state) {
    case OS_STARTING:
        return p->open ? lost(p, now) : begin(p, now, now);
    case OS_WAITING:
        return begin(p, now, now);
    default:
        p->due = NEVER;
        return close(p); /* A paused stream held long enough. */
    }
}

static unsigned source(player_t *p, player_event_t event, int64_t now)
{
    if (p->state == OS_PAUSED && live(p) && (event == PLAYER_LOST || event == PLAYER_ENDED)) {
        p->due = NEVER; /* Resuming connects again anyway. */
        return close(p);
    }
    switch (event) {
    case PLAYER_MOVED:
        if (++p->moves > PLAYER_MOVES)
            return give_up(p, OS_PLAY_REFUSED);
        p->opened = now;
        return PLAYER_DO_CLOSE | PLAYER_DO_OPEN;
    case PLAYER_BUFFERED:
        p->ready = true;
        if (p->state == OS_STARTING) {
            p->state = OS_PLAYING;
            p->due = NEVER;
        }
        return 0;
    case PLAYER_EMPTY:
        p->ready = false;
        if (p->state == OS_PLAYING) {
            p->state = OS_STARTING;
            p->due = now + PLAYER_START_US;
        }
        return 0;
    case PLAYER_ENDED:
        return ended(p, now);
    case PLAYER_LOST:
        return live(p) ? lost(p, now) : bad(p, OS_PLAY_REFUSED, now);
    case PLAYER_REFUSED:
        return bad(p, OS_PLAY_REFUSED, now);
    case PLAYER_NOT_MP3:
        return bad(p, OS_PLAY_NOT_MP3, now);
    case PLAYER_NO_MEMORY:
        return give_up(p, OS_PLAY_NO_MEMORY);
    default:
        return 0;
    }
}

unsigned player_start(player_t *p, int count, uint32_t live, int first, int64_t now)
{
    unsigned todo = close(p);
    *p = (player_t){.count = (uint8_t)count, .live = live, .opened = p->opened};
    if (count <= 0 || count > OS_TRACKS_MAX || first < 0 || first >= count)
        return todo | give_up(p, OS_PLAY_REFUSED);
    return todo | go_to(p, first, now, now);
}

unsigned player_event(player_t *p, player_event_t event, int32_t value, int64_t now)
{
    switch (event) {
    case PLAYER_TICK:
        return tick(p, now);
    case PLAYER_PAUSE:
        return pause(p, now);
    case PLAYER_RESUME:
        return resume(p, now);
    case PLAYER_STEP:
        if (!p->count)
            return 0;
        p->broken = 0;
        return go_to(p, ((p->track + value) % p->count + p->count) % p->count,
                     now + PLAYER_SETTLE_US, now);
    case PLAYER_SEEK:
        return seek(p, value, now);
    case PLAYER_STOP:
        p->state = OS_SILENT;
        p->why = OS_PLAY_FINE;
        p->due = NEVER;
        return close(p);
    default:
        return p->open ? source(p, event, now) : 0;
    }
}
