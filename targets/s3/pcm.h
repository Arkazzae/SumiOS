#pragma once
#include <stdbool.h>
#include <stdint.h>

/* One foreground device lease. Each block on the codec side is 256
 * mono samples at 44.1 kHz. The package side runs at one quarter rate. */
void s3_pcm_close(void);
/* The microphone does not work any more. It goes off, and os_record still
 * gives what waits, until the end of the app closes the rest. */
void s3_pcm_fail(void);
/* Drops what waits. */
void s3_pcm_clear(void);
/* The volume is 0. A game or a film goes on in silence, the recorder ends.
 * What the microphone heard is no sound of the speaker, and stays. */
void s3_pcm_mute(void);
bool s3_pcm_input(void);
bool s3_pcm_active(void);
bool s3_pcm_queued(void);
/* Recorder waits for a drain between draws. A game keeps drawing and appending. */
bool s3_pcm_wait(void);
/* The app wants the newest sound and may miss some, unlike Recorder. */
bool s3_pcm_newest(void);
/* No room for another block. Never for an app that wants the newest. */
bool s3_pcm_full(void);
bool s3_pcm_push(const int16_t *samples);
void s3_pcm_output(int16_t *samples);
