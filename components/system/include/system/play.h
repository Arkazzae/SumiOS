/* The list that plays, for the home screen: the same facts and controls whichever app's list it is.
 *
 * Like the radios, the facts are copied only when they changed, and a function given to play_start
 * says when they did. The controls return at once and the sound follows them at once. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "sumios/play.h"

enum { PLAY_TEXT_MAX = 95 }; /* Bytes of the title and the line, cut at a whole character. */

typedef struct {
    uint32_t version;     /* Zero before the first copy. */
    uint8_t state;        /* os_play_state_t, OS_SILENT when there is no list. */
    uint8_t why;          /* os_play_why_t, while waiting or broken. */
    uint8_t track, count; /* `count` is 0 when there is no list. */
    bool live;
    uint16_t colour;
    uint32_t seconds, length; /* Played of this track, and its length, 0 when not known. */
    /* The app's picture where it lies in flash, readable for as long as it is given here, or NULL:
     * then the first letter of the title stands for it. */
    const os_picture_t *picture;
    char title[PLAY_TEXT_MAX + 1], line[PLAY_TEXT_MAX + 1];
    char says[OS_SAYS_MAX + 1]; /* What the stream says it plays, "" when nothing. */
    char owner[16];             /* The id of the app whose list it is, zeros for the system. */
} play_facts_t;

/* `changed` is called from any task when the facts changed, and must only wake something. */
void play_start(void (*changed)(void));

/* Copies the facts if they changed since `out` was filled, and says whether they did. */
bool play_facts(play_facts_t *out);

bool play_nami(const os_track_t *tracks, int count, int first);
void play_pause(bool pause); /* Pause or resume. */
void play_step(int by);      /* Next or previous. */
void play_stop(void);

/* Flash from `from` on is about to be erased: a list with pictures there stops. */
void play_forget(const void *from, uint32_t size);

/* For tests on the device. */

/* Plays into a sink that only counts and takes as long as the chip with a queue of `queue_ms`
 * would. The sound chip is never switched on. Call before anything plays, then again to change the
 * queue. */
void play_silent(unsigned queue_ms);

typedef struct {
    uint32_t frames;        /* Decoded. */
    uint32_t mean, worst;   /* Cycles per decoded frame, from the start of the call to its end. */
    uint32_t late;          /* Blocks the silent sink got after its queue ran dry. */
    uint32_t sound_unused;  /* Bytes of stack never used by the sound task, */
    uint32_t stream_unused; /* and by the stream tasks so far, 0 for none yet. */
    int64_t asked, first;   /* When os_play was last called, and the first sample after it. */
} play_stats_t;

void play_stats(play_stats_t *out, bool reset);
