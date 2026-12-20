/* One cooperative producer owns both the codec and the DMA ring. App
 * callbacks run on this core and can replace a pending effect at any time. */
#include "speaker.h"
#include "effects.h"
#include "bus.h"
#include "es8311.h"
#include "i2s.h"
#ifdef S3_CARD
#include "voice.h"
#include "pcm.h"
#include "playback.h"
#include "player/mix.h"
#endif
#include <string.h>

enum { IDLE, WAKING, PLAYING, FADING };
static struct {
    unsigned stage, next, level;
    uint32_t wrote, delay, retired, last_sound;
    bool failed;
} speaker;

static bool have_audio(void)
{
#ifdef S3_CARD
    if (s3_voice()->state == VOICE_PLAY || s3_pcm_queued() || s3_play_ready())
        return true;
#endif
    return s3_effect_pending();
}

static void fill(int16_t *samples)
{
#ifdef S3_CARD
    if (s3_voice()->state == VOICE_PLAY || s3_pcm_queued() || s3_play_ready()) {
        static player_mix_t mix = {.gain = PLAYER_FULL};
        int16_t alert[S3_FRAMES];
        bool effect = s3_effect_pending();
        if (effect)
            s3_effect_fill(alert, S3_FRAMES);
        if (s3_voice()->state == VOICE_PLAY)
            s3_voice_output(samples);
        else if (s3_pcm_queued())
            s3_pcm_output(samples);
        else
            s3_play_output(samples);
        player_mix(&mix, samples, effect ? alert : NULL, S3_FRAMES, true);
        return;
    }
#endif
    s3_effect_fill(samples, S3_FRAMES);
}

bool s3_speaker_pending(void)
{
    return speaker.stage != IDLE || have_audio();
}

static bool put(uint8_t reg, uint8_t value)
{
    return s3_bus_write(ES_ADDRESS, reg, &value, 1);
}

static void shutdown(bool failed)
{
    if (speaker.stage != FADING) {
        speaker.stage = FADING;
        speaker.next = speaker.delay = 0;
    }
    if (failed) {
        speaker.failed = true;
        s3_effect_clear();
    }
}

/* Never hold the CPU through reset, the analogue wake or the fade.
 * Fill retired descriptors with silence even while the DAC is muted. */
int s3_speaker_step(uint32_t now, unsigned volume)
{
    if (!volume)
        s3_effect_clear();
    if (speaker.stage == IDLE) {
        if (!s3_speaker_pending())
            return S3_SILENT;
        if (!s3_tx_start()) {
            s3_effect_clear();
            return S3_SPEAKER_ERROR;
        }
        speaker.stage = WAKING;
        speaker.retired = now;
        speaker.next = speaker.delay = 0;
        speaker.failed = false;
    }

    int16_t *samples;
    int slot = s3_tx_take(&samples);
    if (slot < 0 || (!slot && now - speaker.retired > 60)) {
        shutdown(true);
    } else if (slot) {
        speaker.retired = now;
        if (speaker.stage == PLAYING && have_audio()) {
            fill(samples);
            speaker.last_sound = now;
        } else {
            memset(samples, 0, S3_FRAMES * sizeof *samples);
        }
        s3_tx_publish();
    }

    if (now - speaker.wrote < speaker.delay)
        return slot > 0 ? 0 : 1;
    if (speaker.stage == WAKING && speaker.next == ES_WAKE_COUNT) {
        speaker.stage = PLAYING;
        speaker.level = UINT32_MAX;
        speaker.last_sound = now;
    }
    if (speaker.stage == PLAYING) {
        if (!volume || (now - speaker.last_sound >= 1000 &&
                        !have_audio())) {
            shutdown(false);
        } else if (speaker.level != volume) {
            if (!put(ES_DAC_VOLUME, es8311_volume(volume)))
                shutdown(true);
            else
                speaker.level = volume;
            return 0;
        } else {
            return slot > 0 ? 0 : 2;
        }
    }
    if (speaker.stage == FADING && speaker.next == ES_SLEEP_COUNT) {
        s3_tx_stop();
        speaker.stage = IDLE;
        if (speaker.failed)
            return S3_SPEAKER_ERROR;
        return s3_speaker_pending() ? 0 : S3_SILENT;
    }

    const es8311_write_t *op = (speaker.stage == WAKING ? es8311_wake : es8311_sleep)
                               + speaker.next++;
    speaker.wrote = now;
    /* Include the partial millisecond before this transaction. */
    speaker.delay = op->wait_ms ? op->wait_ms + 1u : 0;
    if (!put(op->reg, op->value))
        shutdown(true);
    return 0;
}
