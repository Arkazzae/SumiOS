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

/* PARKING leaves the bias and the DAC of the codec standing, DOWN takes all power away. In this order. */
enum { IDLE, WAKING, PLAYING, PARKING, DOWN };

/* BCLK stops after a second of silence. While an app has notes open it runs for a minute after the
 * last one: starting takes 11 ms, and the volume then rises for up to 35 more. The
 * screen stays on for as long unless the user changed it, and on a dark screen the first key only
 * lights it, so running for longer would use the battery for nothing. The bias and the DAC stand until
 * the screen has been dark for DARK, as every change of them can be heard. */
enum { QUIET = 1000, NOTES_QUIET = 60000, DARK = 30000 };
static struct {
    unsigned stage, next, level;
    uint32_t wrote, delay, retired, last_sound, dark_from;
    bool failed, rested, refilled, down; /* `down`: power down at the next turn. */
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

#ifdef S3_CARD
/* One draw can emulate two frames, then wait for the display. Between
 * frames the app hands us PCM on this same core. Give DMA every free
 * block now. Leave codec writes and fault handling to the sound task. */
void s3_speaker_feed(void)
{
    if (speaker.stage != WAKING && speaker.stage != PLAYING)
        return;
    for (unsigned i = 0; i < S3_BUFFERS; ++i) {
        int16_t *samples;
        if (s3_tx_take(&samples) <= 0)
            break;
        if (speaker.stage == WAKING) {
            memset(samples, 0, S3_FRAMES * sizeof *samples);
            s3_tx_publish(true);
        } else {
            s3_tx_publish(fill(samples));
        }
        speaker.refilled = true;
    }
}
#endif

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
    return speaker.stage != IDLE || speaker.down || have_audio() || notes_open();
}

static bool put(uint8_t reg, uint8_t value)
{
    return s3_bus_write(ES_ADDRESS, reg, &value, 1);
}

static uint8_t chip(uint8_t reg)
{
    uint8_t value;
    return s3_bus_read(ES_ADDRESS, reg, &value, 1) ? value : ES_POWER_OFF;
}

unsigned s3_codec_first(void)
{
    return es8311_stands(chip(ES_RESET), chip(ES_POWER), chip(ES_OUTPUT)) ? ES_CHARGE_COUNT : 0;
}

void s3_speaker_dark(bool dark, uint32_t now)
{
#ifdef S3_CARD
    dark = dark && !s3_voice_capture() && !s3_pcm_input();
#endif
    if (!dark || s3_speaker_pending()) {
        speaker.dark_from = now;
        speaker.rested = false;
    } else if (!speaker.rested && now - speaker.dark_from >= DARK) {
        speaker.rested = true;
        speaker.down = chip(ES_POWER) != ES_POWER_OFF;
    }
}

static void shutdown(unsigned stage, bool failed)
{
    if (speaker.stage < stage) {
        speaker.stage = stage;
        speaker.next = speaker.delay = 0;
    }
    if (failed) {
        speaker.failed = true;
        forget();
    }
}

/* The next write, or NULL at the end of the stage. */
static const es8311_write_t *next_write(void)
{
    unsigned n = speaker.next;
    if (speaker.stage == WAKING) {
        if (n < ES_CHARGE_COUNT)
            return es8311_charge + n;
        n -= ES_CHARGE_COUNT;
        return n < ES_PLAY_COUNT ? es8311_play + n : NULL;
    }
    if (speaker.stage == PARKING)
        return n < ES_PARK_COUNT ? es8311_park + n : NULL;
    return n < ES_DOWN_COUNT ? es8311_down + n : NULL;
}

/* Never hold the CPU through reset, the charge of the bias or the fade.
 * Fill retired descriptors with silence even while the DAC is muted. */
int s3_speaker_step(uint32_t now, unsigned volume)
{
    if (!volume)
        forget();
#ifdef S3_CARD
    s3_notes_step();
    if (speaker.refilled) {
        speaker.refilled = false;
        speaker.retired = speaker.last_sound = now;
    }
#endif
    if (speaker.stage == IDLE) {
        if (!s3_speaker_pending())
            return S3_SILENT;
        bool down = speaker.down;
        speaker.down = false;
        if (!s3_tx_start()) {
            forget();
            return S3_SPEAKER_ERROR;
        }
#ifdef S3_CARD
        s3_notes_start();
#endif
        speaker.stage = down ? DOWN : WAKING;
        speaker.retired = now;
        speaker.next = down ? 0 : s3_codec_first();
        speaker.delay = 0;
        speaker.failed = false;
    }

    /* An app can draw for several block times in a row. Refill all available
     * slots for its PCM or notes, bounded to one DMA ring per turn. */
    bool pcm = false;
#ifdef S3_CARD
    pcm = s3_pcm_active();
#endif
    int slot;
    bool notes;
    unsigned filled = 0;
    do {
        int16_t *samples;
        notes = false;
        slot = s3_tx_take(&samples);
        if (slot < 0 || (!slot && now - speaker.retired > 60)) {
            shutdown(PARKING, true); /* Not the codec's fault. */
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
    } while (slot > 0 && (notes || pcm) && ++filled < S3_BUFFERS);

    if (now - speaker.wrote < speaker.delay)
        return slot > 0 ? 0 : 1;
    const es8311_write_t *op = speaker.stage == PLAYING ? NULL : next_write();
    if (speaker.stage == WAKING && !op) {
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
            shutdown(PARKING, false);
            op = next_write();
        } else if (speaker.level != volume) {
            if (!put(ES_DAC_VOLUME, es8311_volume(volume)))
                shutdown(DOWN, true);
            else
                speaker.level = volume;
            return 0;
        } else {
            return slot > 0 ? 0 : 2;
        }
    }
    if (!op) {
        s3_tx_stop();
        speaker.stage = IDLE;
        if (speaker.failed)
            return S3_SPEAKER_ERROR;
        return s3_speaker_pending() ? 0 : S3_SILENT;
    }

    ++speaker.next;
    speaker.wrote = now;
    /* Include the partial millisecond before this transaction. */
    speaker.delay = op->wait_ms ? op->wait_ms + 1u : 0;
    if (!put(op->reg, op->value))
        shutdown(DOWN, true);
    return 0;
}
