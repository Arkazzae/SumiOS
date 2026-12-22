/* One cooperative producer owns both the codec and the DMA ring. App
 * callbacks run on this core and can replace a pending effect at any time. */
#include "speaker.h"
#include "effects.h"
#include "bus.h"
#include "es8311.h"
#include "i2s.h"
#ifdef S3_CARD
#include "voice.h"
#include "notes.h"
#include "pcm.h"
#include "playback.h"
#include "player/mix.h"
#endif
#include <string.h>

enum { IDLE, WAKING, PLAYING, FADING };

/* The codec sleeps after a second of silence. While an app has notes open it stays awake for a
 * minute after the last one: waking takes 35 ms, and the DAC then rises for up to 35 more. The
 * screen stays on for as long unless the user changed it, and on a dark screen the first key only
 * lights it, so a codec that is awake for longer would use the battery for nothing. */
enum { QUIET = 1000, NOTES_QUIET = 60000 };
static struct {
    unsigned stage, next, level;
    uint32_t wrote, delay, retired, last_sound;
    bool failed;
} speaker;

static bool have_audio(void)
{
#ifdef S3_CARD
    if (s3_voice()->state == VOICE_PLAY || s3_pcm_queued() || s3_play_ready() || s3_notes_sound())
        return true;
#endif
    return s3_effect_pending();
}

/* Fills the block, and says whether only notes or silence are in it. */
static bool fill(int16_t *samples)
{
#ifdef S3_CARD
    static player_mix_t mix = {.gain = PLAYER_FULL};
    bool effect = s3_effect_pending(), sound = s3_notes_sound();
    if (!effect && (sound ? mix.gain == PLAYER_FULL : !have_audio())) {
        s3_notes_output(samples);
        /* A tone that has ended in silence must not hold back the next note. */
        if (s3_notes_open())
            mix.gain = PLAYER_FULL;
        return true;
    }
    if (sound || s3_voice()->state == VOICE_PLAY || s3_pcm_queued() || s3_play_ready()) {
        int16_t alert[S3_FRAMES];
        if (effect)
            s3_effect_fill(alert, S3_FRAMES);
        /* Notes that something else has ended are silent within the block. */
        if (sound)
            s3_notes_output(samples);
        else if (s3_voice()->state == VOICE_PLAY)
            s3_voice_output(samples);
        else if (s3_pcm_queued())
            s3_pcm_output(samples);
        else
            s3_play_output(samples);
        player_mix(&mix, samples, effect ? alert : NULL, S3_FRAMES, true);
        return false;
    }
#endif
    s3_effect_fill(samples, S3_FRAMES);
    return false;
}

static void forget(void)
{
    s3_effect_clear();
#ifdef S3_CARD
    s3_notes_clear();
#endif
}

static bool notes_open(void)
{
#ifdef S3_CARD
    return s3_notes_open();
#else
    return false;
#endif
}

bool s3_speaker_pending(void)
{
    return speaker.stage != IDLE || have_audio() || notes_open();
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
        forget();
    }
}

/* Never hold the CPU through reset, the analogue wake or the fade.
 * Fill retired descriptors with silence even while the DAC is muted. */
int s3_speaker_step(uint32_t now, unsigned volume)
{
    if (!volume)
        forget();
#ifdef S3_CARD
    s3_notes_step();
#endif
    if (speaker.stage == IDLE) {
        if (!s3_speaker_pending())
            return S3_SILENT;
        if (!s3_tx_start()) {
            forget();
            return S3_SPEAKER_ERROR;
        }
#ifdef S3_CARD
        s3_notes_start();
#endif
        speaker.stage = WAKING;
        speaker.retired = now;
        speaker.next = speaker.delay = 0;
        speaker.failed = false;
    }

    /* A picture takes the time of several blocks, and the next may follow at once. So a turn
     * fills all that is free with notes. Other sound is made a block a turn. */
    int slot;
    bool notes;
    unsigned filled = 0;
    do {
        int16_t *samples;
        notes = false;
        slot = s3_tx_take(&samples);
        if (slot < 0 || (!slot && now - speaker.retired > 60)) {
            shutdown(true);
        } else if (slot) {
            speaker.retired = now;
            if (speaker.stage == PLAYING) {
                if (have_audio())
                    speaker.last_sound = now;
                notes = fill(samples);
#ifdef S3_CARD
            } else if (speaker.stage == WAKING) {
                /* Only notes run on while the DAC is muted. A tone waits. */
                s3_notes_output(samples);
                notes = true;
#endif
            } else {
                memset(samples, 0, S3_FRAMES * sizeof *samples);
            }
            s3_tx_publish(notes);
        }
    } while (notes && ++filled < S3_BUFFERS);

    if (now - speaker.wrote < speaker.delay)
        return slot > 0 ? 0 : 1;
    if (speaker.stage == WAKING && speaker.next == ES_WAKE_COUNT) {
        speaker.stage = PLAYING;
        speaker.level = UINT32_MAX;
        speaker.last_sound = now;
    }
    if (speaker.stage == PLAYING) {
        unsigned quiet = notes_open() ? NOTES_QUIET : QUIET;
        if (!volume || (now - speaker.last_sound >= quiet && !have_audio())) {
#ifdef S3_CARD
            s3_notes_clear();
#endif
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
