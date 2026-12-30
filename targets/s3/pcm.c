/* Foreground package audio. A package never receives a DMA pointer. */
#include "pcm.h"
#include "app.h"
#include "i2s.h"
#include "playback.h"
#include "sumios/devices.h"
#ifdef S3_CARD
#include "speaker.h"
#include "voice.h"
#endif
#include <string.h>

/* A card may stay busy for 250 ms in the middle of a recording, and LONG samples are 371. They lie
 * in the page above the app, which is lent out only while an app is open, so nothing is set aside
 * for them. Without that room the short queue has to do. */
enum { CHUNK = 512, QUEUE = 2 * CHUNK, LONG = 8 * CHUNK, RATIO = 4 };
/* The microphone failed, and what it heard until then waits for the app. */
enum { HEARD = OS_VOICE_OFF - 1 };
_Static_assert(OS_VOICE_RATE * RATIO == 44100 && !(S3_FRAMES % RATIO), "voice rate");

static struct {
    int mode;
    unsigned first, count, size;
    int16_t *at; /* samples, or LONG of them in the page. */
    int16_t samples[QUEUE];
} pcm;

static bool queued_player(const char *id)
{
    return !strcmp(id, "gameboy") || !strcmp(id, "nes") || !strcmp(id, "p8") ||
           !strcmp(id, "pce") || !strcmp(id, "sms") || !strcmp(id, "video");
}

bool s3_pcm_input(void) { return pcm.mode == OS_MICROPHONE; }
bool s3_pcm_active(void) { return pcm.mode > OS_VOICE_OFF; }
bool s3_pcm_queued(void) { return pcm.mode == OS_SPEAKER && pcm.count; }
bool s3_pcm_wait(void) { return s3_pcm_queued() && !queued_player(s3_app_id()); }

void s3_pcm_close(void)
{
    if (pcm.mode == OS_VOICE_OFF)
        return;
#ifdef S3_CARD
    if (s3_pcm_input())
        s3_voice_input_stop();
#endif
    if (pcm.at != pcm.samples) {
        memset(pcm.at, 0, LONG * sizeof *pcm.at);
        s3_app_spare_back(pcm.at);
    }
    memset(&pcm, 0, sizeof pcm);
}

void s3_pcm_fail(void)
{
#ifdef S3_CARD
    s3_voice_input_stop();
#endif
    pcm.mode = HEARD;
}

void s3_pcm_clear(void) { pcm.first = pcm.count = 0; }

void s3_pcm_mute(void)
{
    if (s3_pcm_wait())
        s3_pcm_close();
    else if (s3_pcm_queued())
        pcm.count = 0;
}

/* These apps look at the sound as it comes and keep none of it. */
static bool listener(const char *id)
{
    return !strcmp(id, "tuner") || !strcmp(id, "spectrum");
}

bool os_voice(int mode)
{
    const char *id = s3_app_id();
    if (mode < OS_VOICE_OFF || mode > OS_SPEAKER)
        return false;
    if (strcmp(id, "recorder") && !(listener(id) && mode != OS_SPEAKER) &&
        !(mode != OS_MICROPHONE && queued_player(id)))
        return false;
    if (pcm.mode == mode)
        return true;
    s3_pcm_close();
    if (mode != OS_VOICE_OFF) {
        if (s3_play_pending())
            return false;
#ifdef S3_CARD
        if (s3_voice()->state != VOICE_CLOSED ||
            (mode == OS_MICROPHONE && (s3_speaker_pending() || !s3_voice_input_start())))
            return false;
#endif
    }
    pcm.at = pcm.samples;
    pcm.size = QUEUE;
    int16_t *spare = mode == OS_MICROPHONE && !listener(id) ? s3_app_spare(LONG * sizeof *spare) : NULL;
    if (spare) {
        pcm.at = spare;
        pcm.size = LONG;
    }
    pcm.mode = mode;
    return true;
}

bool s3_pcm_newest(void) { return listener(s3_app_id()); }

/* A listener wants the newest window. A recorder must stop rather
 * than silently drop part of an utterance when a draw falls behind. */
bool s3_pcm_full(void)
{
    return pcm.count + S3_FRAMES / RATIO > pcm.size && !s3_pcm_newest();
}

bool s3_pcm_push(const int16_t *samples)
{
    if (!s3_pcm_input() || s3_pcm_full())
        return false;
    for (unsigned i = 0; i < S3_FRAMES; i += RATIO) {
        int sum = samples[i] + samples[i + 1] + samples[i + 2] + samples[i + 3];
        pcm.at[(pcm.first + pcm.count) % pcm.size] = sum / RATIO;
        if (pcm.count == pcm.size)
            pcm.first = (pcm.first + 1) % pcm.size;
        else
            ++pcm.count;
    }
    return true;
}

size_t os_record(int16_t *samples, size_t count)
{
    if ((!s3_pcm_input() && pcm.mode != HEARD) || !samples || count > CHUNK)
        return 0;
    if (count > pcm.count)
        count = pcm.count;
    for (unsigned i = 0; i < count; ++i)
        samples[i] = pcm.at[(pcm.first + i) % pcm.size];
    pcm.first = (pcm.first + count) % pcm.size;
    pcm.count -= count;
    return count;
}

bool os_replay(const int16_t *samples, size_t count)
{
    if (pcm.mode != OS_SPEAKER || !samples || count > CHUNK || s3_pcm_wait())
        return false;
#ifdef S3_CARD
    /* Even a full queue needs service while the codec is warming up. */
    if (count)
        s3_speaker_feed();
#endif
    if (count > QUEUE - pcm.count)
        return false;
    unsigned end = (pcm.first + pcm.count) % QUEUE;
    size_t tail = count < QUEUE - end ? count : QUEUE - end;
    memcpy(pcm.samples + end, samples, tail * sizeof *samples);
    if (count > tail)
        memcpy(pcm.samples, samples + tail, (count - tail) * sizeof *samples);
    pcm.count += count;
    return true;
}

void s3_pcm_output(int16_t *samples)
{
    for (unsigned i = 0; i < S3_FRAMES; i += RATIO) {
        int16_t value = 0;
        if (s3_pcm_queued()) {
            value = pcm.samples[pcm.first];
            pcm.first = (pcm.first + 1) % QUEUE;
            --pcm.count;
        }
        for (unsigned j = 0; j < RATIO; ++j)
            samples[i + j] = value;
    }
}
