#pragma once

#include <stdbool.h>
#include <stdint.h>

enum voice_state {
    VOICE_CLOSED, VOICE_SCAN, VOICE_READY, VOICE_STARTING, VOICE_RECORDING,
    VOICE_PLAY, VOICE_PAUSED, VOICE_CARD_ERROR, VOICE_AUDIO_ERROR,
    VOICE_FORMAT_ERROR, VOICE_FULL, VOICE_MUTED
};

typedef struct {
    enum voice_state state;
    unsigned seconds, number;
    char path[14];
} voice_t;

/* The foreground tool owns the SD bus until closed. Input, DMA and
 * the display run on the scheduler thread. No ISR can see these files. */
const voice_t *s3_voice(void);
void s3_voice_open(void);
void s3_voice_close(void);
bool s3_voice_key(unsigned key);
bool s3_voice_capture(void);
bool s3_voice_pending(void);
int s3_voice_step(uint32_t now, unsigned volume);

/* The built-in recorder and the foreground PCM service share RX. */
bool s3_voice_input_start(void);
bool s3_voice_input_stop(void);

/* Called only for a retired TX block while the codec is awake. */
void s3_voice_output(int16_t *samples);
