/* What the player does next, from requests, what the source did, and the time. Times are
 * microseconds from any fixed start. Nothing here opens anything: the caller carries out the
 * PLAYER_DO_ bits and reports back with events about the source it opened last. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sumios/play.h"

#define PLAYER_SETTLE_US    (300 * 1000LL)   /* After a step, so that a series connects once. */
#define PLAYER_GAP_US       (1000 * 1000LL)  /* At least between two connections to a stream. */
#define PLAYER_START_US     (15 * 1000000LL) /* To connect and fill the buffer, also again. */
#define PLAYER_RETRY_US     (2 * 1000000LL)  /* The first wait after a loss, doubled each time, */
#define PLAYER_RETRY_MAX_US (64 * 1000000LL) /* up to this. */
#define PLAYER_STEADY_US    (30 * 1000000LL) /* A connection that lasted this long was good. */
#define PLAYER_HOLD_US      (10 * 1000000LL) /* A paused stream stays connected this long. */

enum {
    PLAYER_TRIES = 10, /* Losses in a row before giving up, 6 minutes 22 s in all. */
    PLAYER_MOVES = 5,  /* Redirects and lists in a row for one source. */
};

typedef enum {
    PLAYER_TICK, /* Only time has passed. */
    PLAYER_PAUSE,
    PLAYER_RESUME, /* Also starts again what ended or broke. */
    PLAYER_STEP,   /* `value` is how many tracks, negative for back. */
    PLAYER_SEEK,   /* `value` is seconds into a file. */
    PLAYER_STOP,
    /* About the source opened last. */
    PLAYER_MOVED,    /* A redirect or a list: the caller has the new address, open it. */
    PLAYER_BUFFERED, /* Enough to play. */
    PLAYER_EMPTY,    /* The buffer ran dry. */
    PLAYER_ENDED,    /* No more data: the end of a file, or a stream the server closed. */
    PLAYER_LOST,     /* The network, the connection, the card or the server failed. */
    PLAYER_REFUSED,  /* The server answered no, or the file is not there. */
    PLAYER_NOT_MP3,
    PLAYER_NO_MEMORY,
} player_event_t;

/* What the caller does, in this order. OPEN opens `track`, a file at `seek` seconds. SEEK moves an
 * open file to `seek`. Both empty the buffer. */
enum { PLAYER_DO_CLOSE = 1, PLAYER_DO_OPEN = 2, PLAYER_DO_SEEK = 4 };

typedef struct {
    uint8_t state; /* os_play_state_t */
    uint8_t why;   /* os_play_why_t */
    uint8_t track, count;
    uint8_t losses; /* In a row, for the growing wait. */
    uint8_t broken; /* Files in a row that could not be played. */
    uint8_t moves;
    bool played;   /* A file of the list has played to its end. */
    bool open;     /* A source is open: between DO_OPEN and DO_CLOSE. */
    bool ready;    /* The buffer is full enough, while paused. */
    uint32_t live; /* Bit i: track i is a stream. */
    uint32_t seek;
    int64_t due;    /* Of the next TICK, INT64_MAX for none. */
    int64_t opened; /* When the last stream was opened. */
} player_t;

/* Starts the list at `first`. Returns PLAYER_DO_ bits. */
unsigned player_start(player_t *p, int count, uint32_t live, int first, int64_t now);

/* Returns PLAYER_DO_ bits. */
unsigned player_event(player_t *p, player_event_t event, int32_t value, int64_t now);

/* Whether sound should come out now. Anything else fades to silence. */
static inline bool player_sounds(const player_t *p)
{
    return p->state == OS_PLAYING;
}
