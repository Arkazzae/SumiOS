/* The sound task on core 0, the only one that touches the sound chip. It plays the tones of
 * os_tone over the music of the list. The chip is on only while there is something to hear and
 * for a second after, so that a quick series of tones does not switch it on and off for each. */
#include "sound.h"

#include <string.h>

#include "board/audio.h"
#include "sumios/system.h"
#include "esp_cpu.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "player/mix.h"
#include "synth.h"
#include "system/services.h"

#define HOLD_US (1000 * 1000LL)

enum {
    BLOCK = 256, /* Samples made at a time, 5.8 ms. */
    RETRY_MS = 100,
    SEEK_MS = 5, /* Between looks at the ring while finding where to seek to. */
    STACK = 4096,
    PRIORITY = 6, /* Above the stream task and the radio task. */
    CORE = 0,
};

static struct {
    portMUX_TYPE lock;
    bool started, fresh, silent;
    unsigned hz, ms;
    sound_music_t *want;
    sound_music_t *_Atomic current;
    TaskHandle_t task;
    int64_t depth, since, queued; /* The silent sink: its queue, and samples since `since`. */
    sound_stats_t stats;
} s = {.lock = portMUX_INITIALIZER_UNLOCKED};

static bool sink_start(void)
{
    if (!s.silent) {
        static bool told; /* What starts after the first frame, for the length of a trial. */
        bool on = audio_start();
        if (on && !told)
            ESP_LOGI("sound", "audio started at %lld ms", esp_timer_get_time() / 1000);
        told |= on;
        return on;
    }
    s.since = esp_timer_get_time();
    s.queued = 0;
    return true;
}

static int64_t dry(void)
{
    return s.since + s.queued * 1000000 / AUDIO_RATE;
}

/* The silent sink waits as the chip's queue would, and counts the times it ran dry. The chip takes
 * a block only when a buffer of the same size has played, so the next block is due when the queue
 * holds `depth`, which is one block less than the whole queue. */
static void sink_play(const int16_t *samples, size_t count)
{
    if (!s.silent) {
        audio_play(samples, count);
        return;
    }
    int64_t now = esp_timer_get_time();
    if (now > dry()) {
        s.stats.late += s.queued > 0;
        s.since = now;
        s.queued = 0;
    }
    s.queued += (int64_t)count;
    int64_t wait = dry() - s.depth - now;
    if (wait > 0)
        vTaskDelay(pdMS_TO_TICKS((wait + 999) / 1000));
}

/* Nothing to play: the chip plays silence until the next block, which is not late. */
static void sink_rest(void)
{
    s.queued = 0;
}

static void sink_stop(void)
{
    if (!s.silent) {
        audio_stop();
        return;
    }
    int64_t wait = dry() + 40000 - esp_timer_get_time(); /* audio_stop fades for 40 ms. */
    if (wait > 0)
        vTaskDelay(pdMS_TO_TICKS((wait + 999) / 1000));
}

static void say(sound_music_t *m, uint32_t bit)
{
    if (!(atomic_fetch_or(&m->said, bit) & bit))
        play_poke();
}

/* A new source: the stream task has stopped writing and waits for this. */
static void follow(sound_music_t *m)
{
    uint32_t source = atomic_load_explicit(&m->source, memory_order_acquire);
    if (source == atomic_load_explicit(&m->taken, memory_order_relaxed))
        return;
    player_ring_clear(&m->ring);
    m->have = m->at = m->frames = m->done = 0;
    m->skip = m->junk = 0;
    m->waiting = false;
    if (!m->keep) {
        mp3_init(&m->mp3);
        m->rate.rate = 0;
        m->seeking = m->seek > 0;
        atomic_store(&m->length, 0);
    }
    atomic_store(&m->heard, 0);
    atomic_store(&m->said, 0);
    atomic_store_explicit(&m->taken, source, memory_order_release);
}

static void refill(sound_music_t *m)
{
    while (m->skip) {
        size_t n =
            player_ring_read(&m->ring, m->input, m->skip < SOUND_INPUT ? m->skip : SOUND_INPUT);
        if (!n)
            return;
        m->skip -= (uint32_t)n;
    }
    memmove(m->input, m->input + m->at, m->have - m->at);
    m->have -= m->at;
    m->at = 0;
    m->have += (uint16_t)player_ring_read(&m->ring, m->input + m->have, SOUND_INPUT - m->have);
}

static uint32_t length_of(const mp3_t *mp3, uint32_t size)
{
    const mp3_info_t *i = &mp3->info;
    if (i->frames) {
        int64_t samples = (int64_t)i->frames * (mp3->rate >= 32000 ? 1152 : 576);
        samples -= i->delay + i->padding;
        return samples > 0 ? (uint32_t)(samples / mp3->rate) : 0;
    }
    if (size <= mp3->audio || !mp3->kbps)
        return 0;
    return (uint32_t)((uint64_t)(size - mp3->audio) * 8 / (mp3->kbps * 1000u));
}

static void count(uint32_t cycles)
{
    s.stats.frames++;
    s.stats.cycles += cycles;
    s.stats.worst = cycles > s.stats.worst ? cycles : s.stats.worst;
}

/* The next frame into `pcm`: 1, or 0 when the ring has too little now, or -1 when the source is
 * over, which it says. */
static int decode(sound_music_t *m)
{
    for (;;) {
        if (m->skip || m->have - m->at < MP3_MIN_INPUT)
            refill(m);
        /* `end` first: once it is set, the ring holds everything there is. */
        bool end = atomic_load(&m->end) && !player_ring_used(&m->ring);
        size_t have = m->have - m->at, used;
        if (m->skip || (have < MP3_MIN_INPUT && !end))
            return 0;
        uint32_t t = esp_cpu_get_cycle_count();
        int n = mp3_decode(&m->mp3, m->input + m->at, have, end && !m->skip, m->pcm, &used);
        t = esp_cpu_get_cycle_count() - t;
        if (used > have) {
            m->skip = (uint32_t)(used - have); /* A tag longer than what is here. */
            used = have;
        } else {
            m->junk += (uint32_t)used;
        }
        m->at += (uint16_t)used;
        if (n > 0) {
            count(t);
            if (!m->rate.rate)
                atomic_store(&m->length, length_of(&m->mp3, m->size));
            if (m->rate.rate != m->mp3.rate)
                player_rate_start(&m->rate, m->mp3.rate);
            m->channels = m->mp3.channels;
            m->frames = (uint16_t)n;
            m->done = 0;
            m->junk = 0;
            return 1;
        }
        /* Junk after a good frame is skipped for as long as it lasts. */
        bool played = m->rate.rate;
        /* A stream that began with a file, such as a greeting, goes on past the end that the
         * file's Info frame set. A stream has no size. */
        if (!n && used && played && !m->size && m->mp3.info.frames)
            mp3_init(&m->mp3);
        if ((!used && end) || (!played && m->junk > PLAYER_RING)) {
            say(m, played ? SOUND_DRAINED : SOUND_NOT_MP3);
            m->waiting = true;
            return -1;
        }
        if (!used)
            return 0;
    }
}

/* Decodes the first frame, which gives the rate and the seek table, and asks for the place. */
static void find(sound_music_t *m)
{
    if (decode(m) <= 0)
        return;
    m->jump = mp3_seek(&m->mp3, m->seek * m->mp3.rate);
    m->frames = 0;
    m->seeking = false;
    m->waiting = true;
    say(m, SOUND_JUMP);
}

static size_t fill(sound_music_t *m, int16_t *out, size_t n, bool sounds)
{
    size_t made = 0;
    while (made < n && !m->waiting && !m->seeking) {
        if (m->done < m->frames) {
            size_t got;
            m->done += (uint16_t)player_resample(&m->rate, m->pcm + m->done * m->channels,
                                                 m->frames - m->done, m->channels, out + made,
                                                 n - made, &got);
            made += got;
        } else {
            int r = decode(m);
            if (!r && sounds)
                say(m, SOUND_EMPTY);
            if (r <= 0)
                break;
        }
    }
    atomic_fetch_add(&m->heard, (uint32_t)made);
    if (made && !s.stats.first)
        s.stats.first = esp_timer_get_time();
    return made;
}

static void run(void *unused)
{
    static int16_t block[BLOCK], tone[BLOCK];
    synth_t synth = {0};
    player_mix_t mix = {0};
    sound_music_t *music = NULL;
    bool on = false;
    int64_t quiet = 0;
    for (;;) {
        taskENTER_CRITICAL(&s.lock);
        if (s.fresh)
            synth_tone(&synth, s.hz, s.ms);
        s.fresh = false;
        sound_music_t *want = s.want;
        taskEXIT_CRITICAL(&s.lock);
        if (want != music && !mix.gain) {
            music = want;
            atomic_store(&s.current, music);
        }
        bool sounds = false, seeking = false;
        if (music) {
            follow(music);
            sounds = music == want && atomic_load(&music->sounds);
            if (music->seeking && !music->waiting)
                find(music);
            seeking = music->seeking && !music->waiting;
        }
        bool toned = synth.left || synth.gain;
        int64_t now = esp_timer_get_time();
        if (!toned && !sounds && !mix.gain) {
            int64_t left = on ? quiet + HOLD_US - now : INT64_MAX;
            if (on && left <= 0) {
                sink_stop();
                on = false;
                continue;
            }
            TickType_t wait = seeking ? pdMS_TO_TICKS(SEEK_MS)
                              : on    ? pdMS_TO_TICKS(left / 1000 + 1)
                                      : portMAX_DELAY;
            sink_rest();
            ulTaskNotifyTake(pdTRUE, wait);
            continue;
        }
        if (!on && !(on = sink_start())) {
            mix.gain = 0; /* Nothing to fade without the chip. */
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(RETRY_MS));
            continue;
        }
        if (toned)
            synth_fill(&synth, tone, BLOCK);
        size_t made = music && (sounds || mix.gain) ? fill(music, block, BLOCK, sounds) : 0;
        memset(block + made, 0, (BLOCK - made) * sizeof *block);
        player_mix(&mix, block, toned ? tone : NULL, BLOCK, sounds);
        sink_play(block, BLOCK);
        quiet = now;
    }
}

void sound_start(void)
{
    static StaticTask_t task;
    static StackType_t stack[STACK];
    taskENTER_CRITICAL(&s.lock);
    bool first = !s.started;
    s.started = true;
    taskEXIT_CRITICAL(&s.lock);
    if (first)
        s.task =
            xTaskCreateStaticPinnedToCore(run, "sound", STACK, NULL, PRIORITY, stack, &task, CORE);
}

void sound_kick(void)
{
    if (s.task)
        xTaskNotifyGive(s.task);
}

void sound_music(sound_music_t *music)
{
    sound_start();
    taskENTER_CRITICAL(&s.lock);
    s.want = music;
    taskEXIT_CRITICAL(&s.lock);
    sound_kick();
    while (atomic_load(&s.current) != music)
        vTaskDelay(1);
}

static void ask(unsigned hz, unsigned ms)
{
    taskENTER_CRITICAL(&s.lock);
    s.hz = hz;
    s.ms = ms;
    s.fresh = true;
    taskEXIT_CRITICAL(&s.lock);
    sound_kick();
}

void os_tone(unsigned hz, unsigned ms)
{
    app_hold();
    sound_start();
    ask(hz, ms);
    app_release();
}

void tone_alert(void)
{
    sound_start();
    ask(880, 400);
}

void tone_end(void)
{
    if (s.started)
        ask(0, 0);
}

void sound_silent(unsigned queue_ms)
{
    s.silent = true;
    s.depth = queue_ms * 1000LL - BLOCK * 1000000LL / AUDIO_RATE;
}

void sound_stats(sound_stats_t *out, bool reset)
{
    *out = s.stats;
    out->unused = s.task ? (uint32_t)uxTaskGetStackHighWaterMark(s.task) : 0;
    if (reset)
        s.stats = (sound_stats_t){0};
}
