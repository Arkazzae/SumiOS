/* Sound at any rate the decoder gives, 8 to 48 kHz, made into mono at 44.1 kHz for the chip.
 *
 * A windowed sinc of 8 taps, Kaiser window with beta 5, cut at half the input rate, in 64 phases
 * taken at the nearest one, Q14. Against exact resampling a sine keeps 44 dB of signal to error up
 * to a fifth of the input rate and 25 dB at 0.35 of it. Encoders cut the top of the band anyway.
 * 44.1 kHz in is only mixed to mono. */
#pragma once

#include <stddef.h>
#include <stdint.h>

enum { PLAYER_RATE = 44100, PLAYER_TAPS = 8, PLAYER_PHASES = 64 };

/* The rows of taps, from 0 to 64/64 of the way between two input samples: 1,040 bytes. */
extern const int16_t player_taps[PLAYER_PHASES + 1][PLAYER_TAPS];

typedef struct {
    uint32_t rate; /* Of the input. */
    uint32_t frac; /* How far the next output lies past window sample 3, in 1/44100 of a sample. */
    uint32_t at;   /* Where the newest sample is. */
    int16_t window[2 * PLAYER_TAPS]; /* The last 8 samples, twice, so they are always in a row. */
} player_rate_t;

void player_rate_start(player_rate_t *r, uint32_t rate);

/* Takes up to `frames` frames of `channels` interleaved samples and writes up to `room` samples
 * to `out`. Returns the frames it took and sets *made. The rest of the input is for the next call;
 * how it is cut into calls does not change the output. */
size_t player_resample(player_rate_t *r, const int16_t *in, size_t frames, unsigned channels,
                       int16_t *out, size_t room, size_t *made);
