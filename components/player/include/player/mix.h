/* The last step before the chip: tones of apps over the music, the music quieter while a tone
 * sounds, and short ramps so that pausing, resuming and ducking make no click. Mono, 44.1 kHz. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    PLAYER_FULL = 1 << 15,           /* Gain of the music, Q15: unchanged. */
    PLAYER_DUCK = PLAYER_FULL / 4,   /* Under a tone, 12 dB down. */
    PLAYER_FADE = PLAYER_FULL / 256, /* Per sample: from silence to full in 5.8 ms. */
};

typedef struct {
    int32_t gain; /* Of the music, 0 to PLAYER_FULL. */
} player_mix_t;

/* Mixes `n` samples in place in `music`. `tone` is NULL or n samples to add over it. While
 * `sounds` is false the music fades out, and once it is silent `music` is only the tone. */
void player_mix(player_mix_t *m, int16_t *music, const int16_t *tone, size_t n, bool sounds);
