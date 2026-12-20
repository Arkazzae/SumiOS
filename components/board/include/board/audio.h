/* Sound from the speaker, or from the headphones while they are in: an ES8311 codec on I2S. The
 * amplifier has no pin of its own, so it is silent exactly when the codec is off.
 *
 * Samples are 16 bits and mono at AUDIO_RATE: the codec has one output. One task plays: it calls
 * audio_start first, and its core takes the interrupts. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { AUDIO_RATE = 44100 };

/* Wakes the codec and fades in to the volume. Takes about 25 ms. False when there is not enough
 * memory, and then the other calls must wait for one that succeeds. */
bool audio_start(void);

/* Queues `count` samples and waits while more than 58 ms are queued. */
void audio_play(const int16_t *samples, size_t count);

/* Lets the queue play out, fades to silence and switches the codec off. Takes about 60 ms. */
void audio_stop(void);

/* 0 is silent, 10 as loud as the speaker takes, in even steps. Any task may call it. */
void audio_volume(int level);

/* The ADC shares the clock and data bus with playback. */
bool microphone_start(void);
size_t microphone_read(int16_t *out, size_t count);
void microphone_stop(void);
