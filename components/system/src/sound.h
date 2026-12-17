/* Between the sound task, which owns the sound chip, and the stream task of a list.
 *
 * The stream task writes the MP3 bytes of one source after another into `ring`. Before each new
 * source it stops writing, says what comes next and counts `source` on, then waits until the sound
 * task has emptied the ring and set its decoder up for it. The sound task decodes, changes the
 * rate, mixes the tones in and feeds the chip. What it finds goes back as bits of `said`, with a
 * poke, and it never waits for the stream task. */
#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>

#include "audio/mp3.h"
#include "player/resample.h"
#include "player/ring.h"

enum {
    SOUND_EMPTY = 1,   /* The ring ran dry while playing. */
    SOUND_DRAINED = 2, /* The source ended and all of it has played. */
    SOUND_NOT_MP3 = 4, /* No frame in a ring's worth of bytes, or in the whole source. */
    SOUND_JUMP = 8,    /* Read on from `jump`, then count `source` on with `keep`. */
    SOUND_INPUT = 2048,
};

typedef struct {
    player_ring_t ring;

    /* From the stream task, set before `source` moves on. */
    uint32_t seek; /* Seconds into a file where the new source starts. */
    uint32_t size; /* Bytes of a file, for its length when it has no Xing frame. */
    bool keep;     /* The bytes go on from `jump`: keep the decoder. */
    _Atomic uint32_t source;
    _Atomic bool end;    /* No more bytes come for this source. */
    _Atomic bool sounds; /* Play, or fade out and stop taking bytes. */

    /* From the sound task. */
    _Atomic uint32_t taken;  /* The last `source` it has set up for. */
    _Atomic uint32_t said;   /* SOUND_ bits, taken by the stream task. */
    _Atomic uint32_t heard;  /* Samples at 44.1 kHz played of this source. */
    _Atomic uint32_t length; /* Seconds of a file, 0 until known. */
    uint32_t jump;           /* Byte of the file, with SOUND_JUMP. */

    /* The sound task's own. */
    bool seeking, waiting; /* Decoding to find the rate before a seek; waiting for the jump. */
    uint8_t channels;
    uint16_t have, at;     /* Of `input`. */
    uint16_t frames, done; /* Of `pcm`. */
    uint32_t skip;         /* Bytes of a long tag still to drop from the ring. */
    uint32_t junk;         /* Bytes taken since the last frame that gave samples. */
    player_rate_t rate;
    mp3_t mp3;
    int16_t pcm[2 * MP3_MAX_SAMPLES];
    uint8_t input[SOUND_INPUT];
} sound_music_t;

/* Starts the task once. */
void sound_start(void);

/* Plays `music`, or none. Returns when the sound task has let go of the last one. */
void sound_music(sound_music_t *music);

/* Wakes the sound task after `sounds` or `source` changed. */
void sound_kick(void);

/* Called in the sound task after it set bits in `said`. Must not wait. */
void play_poke(void);

/* Decoding, for play_stats. */
typedef struct {
    uint32_t frames, worst, late, unused;
    uint64_t cycles;
    int64_t first; /* When the first sample of music went to the chip, 0 not yet. */
} sound_stats_t;

void sound_stats(sound_stats_t *out, bool reset);
void sound_silent(unsigned queue_ms);
