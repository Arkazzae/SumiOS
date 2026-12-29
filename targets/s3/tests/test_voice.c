#include "test.h"
#include "files_disk.h"
#include "silence.h"
#include "codec_model.h"
#include "sumios/system.h"
#include "sumios/devices.h"
#include "audio/mp3.h"
#include "player/resample.h"
#include "../pcm.h"
#include "../bus.h"
#include "../card/files.h"
#include "../keys.h"
#include "../speaker.h"
#include "../voice.h"
#include "../app.h"
#include "../playback.h"
#include "../notes.h"

#define S3_I2S_TEST
#include "../i2s.c"

static unsigned now;
static const char *owner = "player";

const char *s3_app_id(void) { return owner; }
void s3_app_deny(void) {}

bool os_time(os_time_t *time)
{
    (void)time;
    return false;
}

bool s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    CHECK(started && address == ES_ADDRESS && count == 1);
    return codec_write(reg, *data, now);
}

bool s3_bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t count)
{
    CHECK(address == ES_ADDRESS && count == 1);
    return codec_read(reg, data, now);
}

static bool bias(void)
{
    return es8311_stands(codec.regs[ES_RESET], codec.regs[ES_POWER], codec.regs[ES_OUTPUT]);
}

static int step(unsigned volume)
{
    int delay = s3_voice_step(now, volume);
    if (delay > 0)
        now += delay;
    return delay;
}

static void drain(void)
{
    for (unsigned i = 0; i < 5000 && s3_voice_pending(); ++i)
        step(5);
    CHECK(!s3_voice_pending());
    CHECK(!started);
}

static void setup(bool wide)
{
    CHECK(!started);
    files_fixture(wide);
    memset(&audio_model, 0, sizeof audio_model);
    now = UINT32_MAX - 100;
    codec_reset();
    s3_voice_open();
    drain();
    CHECK_EQ(s3_voice()->state, VOICE_READY);
    CHECK(!s3_voice()->number);
    CHECK(!codec.writes);
}

static void start_memo(void)
{
    CHECK(s3_voice_key('R'));
    CHECK_EQ(s3_voice()->state, VOICE_STARTING);
    CHECK_EQ(step(5), 0);
    CHECK(started && receiving);
    for (unsigned i = 0; i < 130 && s3_voice()->state == VOICE_STARTING; ++i) {
        capture();
        now += 6;
        step(5);
    }
    CHECK_EQ(s3_voice()->state, VOICE_RECORDING);
    CHECK_EQ(codec.regs[ES_CLOCK], 0xba);
    CHECK_EQ(codec.regs[0x0a], 12);
    CHECK_EQ(codec.regs[0x14], 0x18);
    CHECK_EQ(codec.regs[ES_RESET], 0x80);
}

static void run(bool wide)
{
    setup(wide);
    CHECK(!s3_voice_key(S3_KEY_ENTER));
    start_memo();
    unsigned moves = codec.moves;
    for (unsigned i = 0; i < 15; ++i) {
        unsigned n = audio_model.tail;
        capture();
        /* Two PCM boundary values in an otherwise silent test block. */
        if (i == 0) {
            blocks[n][0] = INT16_MIN;
            blocks[n][255] = INT16_MAX;
        }
        now += 6;
        step(5);
    }
    os_entry_t e;
    CHECK(!os_look("/VOIC0001.WAV", &e));
    CHECK(s3_voice_key(S3_KEY_ENTER));
    CHECK_EQ(s3_voice()->state, VOICE_READY);
    CHECK_EQ(codec.regs[0x0e], 0x6a);
    CHECK(bias());
    CHECK(!started);
    CHECK_EQ(s3_voice()->number, 1);
    CHECK(!strcmp(s3_voice()->path, "/VOIC0001.WAV"));
    CHECK(os_look("/VOIC0001.WAV", &e));
    CHECK_EQ(e.size, 44 + 16 * 512);
    os_file_t *f = os_open("/VOIC0001.WAV", OS_READ);
    unsigned char wav[44 + 2 * 512];
    CHECK_EQ(os_read(f, wav, sizeof wav), sizeof wav);
    static const unsigned char expected[] = {
        'R','I','F','F',36,32,0,0,'W','A','V','E','f','m','t',' ',
        16,0,0,0,1,0,1,0,68,172,0,0,136,88,1,0,2,0,16,0,'d','a','t','a',0,32,0,0,
    };
    CHECK(!memcmp(wav, expected, sizeof expected));
    CHECK(!wav[556] && wav[557] == 128 && wav[1066] == 255 && wav[1067] == 127);
    CHECK(os_close(f));
    s3_voice_close();
    CHECK_EQ(s3_voice()->state, VOICE_CLOSED);
    s3_voice_open();
    drain();
    CHECK_EQ(s3_voice()->number, 1);
    audio_model.period = 3;
    CHECK(s3_voice_key(S3_KEY_ENTER));
    CHECK_EQ(s3_voice()->state, VOICE_PLAY);
    for (unsigned i = 0; i < 1000 && !audio_model.audible; ++i)
        step(5);
    CHECK_EQ(audio_model.audible, 1);
    CHECK(s3_voice_key(S3_KEY_ENTER));
    drain();
    CHECK_EQ(s3_voice()->state, VOICE_PAUSED);
    CHECK(s3_voice_key(S3_KEY_ENTER));
    drain();
    CHECK_EQ(s3_voice()->state, VOICE_READY);
    CHECK(s3_voice_key(S3_KEY_ENTER));
    CHECK(s3_voice_key(S3_KEY_ESC));
    CHECK_EQ(s3_voice()->state, VOICE_READY);
    CHECK(s3_voice_key(S3_KEY_ENTER));
    step(0);
    CHECK_EQ(s3_voice()->state, VOICE_MUTED);
    CHECK(s3_voice_key(S3_KEY_ENTER));
    drain();
    audio_model.period = 0;
    start_memo();
    CHECK(s3_voice_key(S3_KEY_ESC));
    CHECK(!started);
    CHECK(!os_look("/VOIC0002.WAV", &e));
    start_memo();
    CHECK(s3_voice_key(S3_KEY_ENTER));
    CHECK(os_look("/VOIC0002.WAV", &e));
    CHECK_EQ(e.size, 556);
    CHECK(os_look("/VOIC0001.WAV", &e));
    CHECK_EQ(e.size, 44 + 16 * 512);
    s3_voice_close();
    /* Only the first of all these recordings and replays moved the bias. */
    CHECK_EQ(codec.moves, moves);
    CHECK(bias());

    /* The first one after a restart finds it standing. */
    setup(wide);
    codec_stand(now);
    start_memo();
    CHECK(s3_voice_key(S3_KEY_ESC));
    CHECK_EQ(codec.moves, 0);
    s3_voice_close();
}

static void faults(void)
{
    for (unsigned i = 1; i <= ES_CHARGE_COUNT + 7; ++i) {
        setup(true);
        codec.nack = i;
        CHECK(s3_voice_key('r'));
        for (unsigned j = 0; j < 200; ++j) {
            step(5);
            ++now;
            if (j % 6 == 0)
                capture();
        }
        CHECK_EQ(s3_voice()->state, VOICE_AUDIO_ERROR);
        CHECK(!started);
        s3_voice_close();
    }
    setup(true);
    CHECK(s3_voice_key('r'));
    drain(); /* No RX descriptors retire. */
    CHECK_EQ(s3_voice()->state, VOICE_AUDIO_ERROR);
    s3_voice_close();
    setup(false);
    start_memo();
    model.disconnected = true;
    capture();
    step(5);
    CHECK(!started);
    CHECK_EQ(s3_voice()->state, VOICE_CARD_ERROR);
    model.disconnected = false;
    os_entry_t e;
    CHECK(!os_look("/VOIC0001.WAV", &e) && os_error() == OS_NOT_FOUND);
    s3_voice_close();
    setup(true);
    start_memo();
    codec.nack = codec.writes + 1;
    CHECK(s3_voice_key(S3_KEY_ENTER));
    CHECK(!started && s3_voice()->state == VOICE_AUDIO_ERROR);
    CHECK(!os_look("/VOIC0001.WAV", &e));
    os_file_t *f = os_open("/voic0056.wav", OS_WRITE);
    CHECK(os_write(f, "bad", 3) && os_close(f));
    s3_voice_close();
    s3_voice_open();
    drain();
    CHECK_EQ(s3_voice()->number, 56);
    CHECK(s3_voice_key(S3_KEY_ENTER));
    CHECK_EQ(s3_voice()->state, VOICE_FORMAT_ERROR);
    s3_voice_close();
}

static int64_t time_us;

static unsigned render_blocks(unsigned limit)
{
    int16_t block[S3_FRAMES];
    unsigned count = 0;
    for (unsigned i = 0; s3_play_pending() && i < 30000 && count < limit; ++i) {
        s3_play_time(time_us += 1000);
        s3_play_step();
        if (s3_play_output(block)) {
            for (unsigned j = 0; j < S3_FRAMES; ++j)
                CHECK_EQ(block[j], 0);
            ++count;
        }
    }
    return count;
}

static void music(bool wide)
{
    files_fixture(wide);
    CHECK(os_make_folder("/music"));
    CHECK(silent_file("/music/One.MP3", false, 80, 2048));
    CHECK(silent_file("/music/Two.mp3", true, 12, 0));
    CHECK(silent_file("/music/ignore.bin", false, 3, 0));
    s3_files_release();

    char name[] = "/music/One.MP3", title[] = "One";
    os_track_t track = {.source = name, .title = title};
    os_playing_t view;
    CHECK(!os_play(NULL, 1, 0));
    CHECK(!os_play(&track, 1, 1));
    CHECK(os_play(&track, 1, 0));
    title[0] = name[0] = 'Z';
    CHECK(!os_play(&track, 1, 0));
    CHECK(!os_play(&(os_track_t){.source = "https://example.invalid", .title = "live"}, 1, 0));
    CHECK_EQ(render_blocks(5), 5);
    CHECK(!strcmp(s3_play->title, "One"));
    CHECK(os_playing(&view) && view.state == OS_PLAYING && view.length == 2);
    owner = "files";
    CHECK(!os_playing(&view));
    os_stop();
    os_pause(true);
    CHECK_EQ(s3_play->state, OS_PLAYING);
    CHECK(!os_remove("/music/One.MP3"));
    CHECK(!os_open("/music/One.MP3", OS_WRITE));
    CHECK(!os_rename("/music/One.MP3", "/other.mp3"));
    for (unsigned i = 0; i < 4; ++i)
        CHECK(os_open("/info.txt", OS_READ));
    CHECK(!os_open("/info.txt", OS_READ));
    s3_files_release();
    CHECK(model.started);
    CHECK_EQ(render_blocks(355), 355);
    CHECK_EQ(render_blocks(10), 0);
    CHECK_EQ(s3_play->state, OS_SILENT);
    CHECK(!model.started);
    owner = "player";
    os_pause(false);
    CHECK_EQ(render_blocks(1), 1);
    os_pause(true);
    os_play_seek(1);
    CHECK(!s3_play_pending());
    CHECK(!render_blocks(5));
    os_pause(false);
    CHECK_EQ(render_blocks(1), 1);
    CHECK(os_playing(&view) && view.seconds == 1);
    os_play_seek(UINT32_MAX);
    CHECK(!render_blocks(10));
    CHECK_EQ(s3_play->state, OS_SILENT);
    os_stop();
    CHECK(!os_playing(&view));

    owner = "";
    s3_play_scan();
    CHECK(s3_play_scanning());
    CHECK(!render_blocks(10));
    CHECK(!s3_play_scanning() && s3_play->count == 2 && s3_play->state == OS_PAUSED);
    CHECK(!strcmp(s3_play->title, "One.MP3"));
    s3_play_move(-1);
    CHECK_EQ(s3_play->track, 1);
    CHECK(!strcmp(s3_play->title, "Two.mp3"));
    CHECK_EQ(render_blocks(60), 50); /* 12 frames resampled from 48 kHz. */
    CHECK(s3_play->state == OS_SILENT);
    s3_play_move(1);
    CHECK_EQ(render_blocks(500), 410);
    CHECK_EQ(s3_play->state, OS_SILENT);

    os_track_t broken[] = {
        {.source = "/missing.mp3", .title = "missing"},
        {.source = "/info.txt", .title = "text"},
    };
    CHECK(os_play_compact(broken, 2, 0));
    CHECK(!render_blocks(50));
    CHECK(s3_play->state == OS_BROKEN && s3_play->why == OS_PLAY_NOT_MP3);
    os_stop();
    CHECK(silent_file("/music/long.mp3", false, 180, 0));
    s3_files_release();
    CHECK(os_play_compact(&(os_track_t){.source = "/music/long.mp3", .title = "long"}, 1, 0));
    CHECK_EQ(render_blocks(1), 1);
    model.disconnected = true;
    CHECK(render_blocks(900) < 809);
    CHECK(s3_play->state == OS_BROKEN && s3_play->why == OS_PLAY_REFUSED);
    model.disconnected = false;
    os_stop();
    CHECK(!model.started);
    s3_files_release();
    owner = "player";
}

/* ---- The player's work memory -------------------------------------------- */

enum { MP3_FILE = 24576, HASH = 0x811c9dc5 };
static uint8_t mp3[MP3_FILE];
static size_t mp3_size;

static uint32_t mix(uint32_t h, int16_t sample) { return (h ^ (uint16_t)sample) * 16777619u; }

static void load(const char *name)
{
    char path[64];
    snprintf(path, sizeof path, "tests/data/mp3/%s.mp3", name);
    FILE *f = fopen(path, "rb");
    CHECK(f);
    mp3_size = fread(mp3, 1, sizeof mp3, f);
    CHECK(mp3_size && feof(f));
    fclose(f);
}

/* The whole file decoded and resampled in one go, in whole blocks: what
 * the player must give, whatever its memory held before the open. */
static uint32_t reference(unsigned *blocks_made)
{
    static mp3_t m;
    static int16_t pcm[MP3_MAX_SAMPLES], out[S3_FRAMES * 2];
    player_rate_t rate = {0};
    uint32_t h = HASH, samples = 0;
    size_t at = 0, used;
    mp3_init(&m);
    do {
        int n = mp3_decode(&m, mp3 + at, mp3_size - at, true, pcm, &used);
        at = used > mp3_size - at ? mp3_size : at + used;
        if (n > 0 && rate.rate != m.rate)
            player_rate_start(&rate, m.rate);
        for (unsigned done = 0; n > 0 && done < (unsigned)n;) {
            size_t made;
            done += player_resample(&rate, pcm + done, n - done, out, S3_FRAMES * 2, &made);
            for (size_t i = 0; i < made; ++i, ++samples)
                h = mix(h, out[i]);
        }
    } while (used);
    for (; samples % S3_FRAMES; ++samples)
        h = mix(h, 0);
    *blocks_made = samples / S3_FRAMES;
    return h;
}

/* Up to limit blocks, their samples added to the hash. */
static unsigned hear(unsigned limit, uint32_t *h)
{
    int16_t block[S3_FRAMES];
    unsigned count = 0;
    for (unsigned i = 0; s3_play_pending() && i < 30000 && count < limit; ++i) {
        s3_play_time(time_us += 1000);
        s3_play_step();
        if (s3_play_output(block)) {
            for (unsigned j = 0; j < S3_FRAMES; ++j)
                *h = mix(*h, block[j]);
            ++count;
        }
    }
    return count;
}

static void whole(const char *path, unsigned blocks_wanted, uint32_t wanted)
{
    uint32_t h = HASH;
    CHECK(os_play(&(os_track_t){.source = path, .title = "real"}, 1, 0));
    CHECK(s3_play_open());
    CHECK_EQ(hear(UINT32_MAX, &h), blocks_wanted);
    CHECK_EQ(h, wanted);
    CHECK_EQ(s3_play->state, OS_SILENT);
    CHECK(!s3_play_open());
}

/* test_voice is built with S3_IDLE_TEST: the decoder and its buffers hold
 * 0xA5 and may not be touched while no file is open. */
static void work_memory(bool wide, const char *name)
{
    files_fixture(wide);
    load(name);
    os_file_t *f = os_open("/real.mp3", OS_WRITE);
    CHECK(f && os_write(f, mp3, mp3_size) && os_close(f));
    CHECK(silent_file("/quiet.mp3", false, 120, 0));
    f = os_open("/text.mp3", OS_WRITE);
    CHECK(f && os_write(f, "not audio", 9) && os_close(f));
    s3_files_release();
    owner = "player";
    unsigned n;
    uint32_t wanted = reference(&n);
    CHECK(n > 20);
    CHECK(!s3_play_open());
    whole("/real.mp3", n, wanted);

    /* The list starts again from its end, on memory left by someone else. */
    uint32_t h = HASH;
    os_pause(false);
    CHECK(s3_play_open());
    CHECK_EQ(hear(UINT32_MAX, &h), n);
    CHECK_EQ(h, wanted);
    CHECK(!s3_play_open());

    /* A long pause: a file stays open and goes on where it was. */
    h = HASH;
    os_pause(false);
    CHECK_EQ(hear(7, &h), 7);
    os_pause(true);
    for (unsigned i = 0; i < 100; ++i) {
        s3_play_time(time_us += 1000000);
        s3_play_step();
    }
    CHECK(s3_play_open());
    os_pause(false);
    CHECK_EQ(hear(UINT32_MAX, &h), n - 7);
    CHECK_EQ(h, wanted);

    /* Stopped before the first step, after it, and while playing. */
    for (unsigned steps = 0; steps < 3; ++steps) {
        CHECK(os_play(&(os_track_t){.source = "/real.mp3", .title = "real"}, 1, 0));
        for (unsigned i = 0; i < steps * steps * 8; ++i) {
            s3_play_time(time_us += 1000);
            s3_play_step();
        }
        CHECK(s3_play_open());
        os_stop();
        CHECK(!s3_play_open() && !s3_play_pending());
        CHECK_EQ(s3_play_step(), -1);
    }

    /* A seek, and one past the end. */
    CHECK(os_play(&(os_track_t){.source = "/quiet.mp3", .title = "quiet"}, 1, 0));
    CHECK_EQ(render_blocks(1), 1);
    os_play_seek(1);
    CHECK_EQ(render_blocks(1), 1);
    os_play_seek(1000);
    CHECK(!render_blocks(10));
    CHECK(!s3_play_open());

    /* A missing and a broken file in front of a good one. */
    os_track_t list[] = {
        {.source = "/gone.mp3", .title = "gone"},
        {.source = "/text.mp3", .title = "text"},
        {.source = "/real.mp3", .title = "real"},
    };
    h = HASH;
    CHECK(os_play(list, 3, 0));
    CHECK_EQ(hear(UINT32_MAX, &h), n);
    CHECK_EQ(h, wanted);
    CHECK(!s3_play_open());
    CHECK(os_play(list, 2, 0));
    CHECK(!render_blocks(10));
    CHECK_EQ(s3_play->state, OS_BROKEN);
    CHECK(!s3_play_open());
    s3_play_stop();
    s3_files_release();
}

static void package_audio(void)
{
    int16_t block[512] = {0}, out[256];
    owner = "files";
    CHECK(!os_voice(OS_MICROPHONE) && !os_voice(OS_SPEAKER));
    CHECK(!os_record(block, 1) && !os_replay(block, 1));
    owner = "tuner";
    CHECK(!os_voice(OS_SPEAKER) && !os_voice(3));
    setup(true);
    CHECK(!os_voice(OS_MICROPHONE)); /* Built-in recorder has the card. */
    s3_voice_close();
    CHECK(os_voice(OS_MICROPHONE));
    CHECK(s3_pcm_input() && started && receiving);
    CHECK(os_voice(OS_MICROPHONE));
    CHECK(!os_replay(block, 1));
    for (unsigned j = 0; j < 130; ++j) {
        capture();
        now += 6;
        step(5);
    }
    CHECK(bias());
    unsigned moves = codec.moves;
    CHECK(!os_record(NULL, 4) && !os_record(block, 513));
    CHECK(os_record(block, 512));
    while (os_record(block, 512)) {}
    unsigned n = audio_model.tail;
    capture();
    for (unsigned j = 0; j < 4; ++j) {
        blocks[n][j] = INT16_MIN;
        blocks[n][4 + j] = INT16_MAX;
    }
    blocks[n][8] = -9;
    now += 6;
    step(5);
    CHECK_EQ(os_record(block, 1), 1);
    CHECK_EQ(block[0], INT16_MIN);
    CHECK_EQ(os_record(block, 512), 63);
    CHECK_EQ(block[0], INT16_MAX);
    CHECK_EQ(block[1], -2);
    for (int i = 0; i < 17; ++i) {
        for (int j = 0; j < 256; ++j)
            out[j] = i;
        CHECK(s3_pcm_push(out));
    }
    for (int half = 0; half < 2; ++half) {
        CHECK_EQ(os_record(block, 512), 512);
        for (int j = 0; j < 512; ++j)
            CHECK_EQ(block[j], 1 + half * 8 + j / 64);
    }
    CHECK(os_voice(OS_VOICE_OFF));
    CHECK(!started && !s3_pcm_active() && !s3_voice_pending());
    CHECK_EQ(codec.regs[0x0e], 0x6a);
    CHECK(bias());
    CHECK_EQ(codec.moves, moves);
    /* The analyser listens like the tuner: no speaker, and the newest samples stay. */
    owner = "spectrum";
    CHECK(!os_voice(OS_SPEAKER) && !os_replay(block, 1));
    CHECK(os_voice(OS_MICROPHONE) && s3_pcm_input());
    for (int i = 0; i < 17; ++i) {
        for (int j = 0; j < 256; ++j)
            out[j] = i;
        CHECK(s3_pcm_push(out));
    }
    CHECK_EQ(os_record(block, 512), 512);
    CHECK_EQ(block[0], 1);
    CHECK(!os_voice(OS_SPEAKER) && os_voice(OS_VOICE_OFF) && !s3_pcm_active());
    owner = "recorder";
    CHECK(os_voice(OS_MICROPHONE));
    codec.nack = codec.writes + 1;
    step(5);
    CHECK(!started && !s3_pcm_active() && !s3_voice_pending());
    codec.nack = 0;
    CHECK(os_voice(OS_MICROPHONE));
    for (int i = 0; i < 16; ++i)
        CHECK(s3_pcm_push(out));
    CHECK(!s3_pcm_push(out));
    s3_pcm_close();
    CHECK(os_voice(OS_SPEAKER));
    CHECK(!os_replay(NULL, 2) && !os_replay(block, 513));
    CHECK(os_replay(block, 65) && s3_pcm_queued() && s3_pcm_wait() && !os_replay(block, 1));
    s3_pcm_output(out);
    for (int i = 0; i < 256; ++i)
        CHECK_EQ(out[i], block[i / 4]);
    CHECK(s3_pcm_queued());
    s3_pcm_output(out);
    for (int i = 0; i < 256; ++i)
        CHECK_EQ(out[i], i < 4 ? block[64] : 0);
    CHECK(!s3_pcm_queued() && os_replay(block, 512));
    audio_model.period = 3;
    drain();
    CHECK(!s3_pcm_queued() && audio_model.audible == 8);
    CHECK(os_replay(block, 1));
    step(0);
    CHECK(!s3_pcm_active() && !s3_voice_pending());
    CHECK(os_voice(OS_MICROPHONE));
    s3_pcm_close();
    CHECK(!started && !s3_pcm_active());

    owner = "nes";
    CHECK(!os_voice(OS_MICROPHONE) && os_voice(OS_SPEAKER));
    CHECK(!os_record(out, 1) && os_replay(block, 184) && !s3_pcm_wait());
    CHECK(s3_pcm_queued() && os_voice(OS_VOICE_OFF) && !s3_pcm_queued());

    /* Video keeps going between chunks, including across the end of the ring. */
    owner = "gameboy";
    CHECK(!os_voice(OS_MICROPHONE) && !os_voice(-1) && os_voice(OS_SPEAKER));
    for (int i = 0; i < 512; ++i)
        block[i] = i + 1;
    CHECK(!os_record(out, 1) && os_replay(block, 490) && os_replay(block + 490, 22));
    CHECK(os_replay(block, 500) && s3_pcm_queued() && !s3_pcm_wait());
    CHECK(!os_replay(block, 13));
    s3_pcm_output(out);
    for (int i = 0; i < 256; ++i)
        CHECK_EQ(out[i], block[i / 4]);
    CHECK(os_replay(block, 76) && !os_replay(block, 1));
    for (int i = 64; i < 1088; i += 64) {
        s3_pcm_output(out);
        for (int j = 0; j < 256; ++j) {
            int at = i + j / 4;
            CHECK_EQ(out[j], block[at < 1012 ? at % 512 : at - 1012]);
        }
    }
    CHECK(!s3_pcm_queued() && os_voice(OS_VOICE_OFF));
    owner = "player";
}

/* Notes and what else wants the sound: the speaker and a list take it, the microphone waits. */
static void notes(void)
{
    static const uint8_t chord[] = {60, 64, 67};
    int16_t block[4] = {0};
    setup(true);
    owner = "recorder";
    CHECK(!os_notes(chord, 3, OS_SINE)); /* Built-in recorder has the card. */
    s3_voice_close();
    CHECK(os_notes(chord, 3, OS_SINE));
    CHECK(!os_voice(OS_MICROPHONE) && !s3_pcm_active());
    for (unsigned i = 0; i < 40; ++i)
        step(5);
    CHECK(started && s3_notes_sound());
    CHECK(!os_voice(OS_MICROPHONE)); /* The codec is awake. */
    CHECK(os_notes(chord, 2, OS_SINE));
    CHECK(os_voice(OS_SPEAKER) && os_replay(block, 4));
    CHECK(!os_notes(chord, 3, OS_SINE));
    step(5);
    CHECK(!s3_notes_open());
    drain();
    CHECK(!s3_notes_sound() && os_voice(OS_VOICE_OFF));

    s3_files_release();
    CHECK(silent_file("/tone.mp3", false, 20, 0));
    s3_files_release();
    CHECK(os_notes(chord, 3, OS_SAW));
    step(5);
    CHECK(os_play(&(os_track_t){.source = "/tone.mp3", .title = "tone"}, 1, 0));
    CHECK(!os_notes(chord, 3, OS_SAW));
    step(5);
    CHECK(!s3_notes_open());
    os_stop();
    CHECK(os_notes(chord, 1, OS_SAW));
    s3_notes_close(); /* What the end of an app does. */
    drain();
    CHECK(!s3_notes_sound());
    owner = "player";
}

/* A foreground frame can occupy several DMA blocks. During a long draw
 * the emulators can submit PCM twice before the scheduler runs again. */
static void busy_frames(const char *app, bool input, bool game)
{
    enum { SAMPLES = 3 * S3_FRAMES / 4 };
    int16_t block[SAMPLES];
    memset(block, 1, sizeof block);
    setup(true);
    s3_voice_close();
    owner = app;
    CHECK(os_voice(input ? OS_MICROPHONE : OS_SPEAKER));
    if (!input)
        CHECK(os_replay(block, SAMPLES));
    s3_voice_step(now, 5);
    unsigned samples = 0;
    for (unsigned frame = 0; frame < 120 && s3_pcm_active(); ++frame) {
        for (unsigned j = 0; j < (game ? 6u : 3u); ++j) {
            if (input)
                capture();
            else
                retire();
        }
        now += game ? 35 : 18;
        if (!game || frame % 2)
            s3_voice_step(now, 5);
        if (input)
            samples += os_record(block, SAMPLES);
        else if (!s3_pcm_wait())
            os_replay(block, SAMPLES);
    }
    CHECK(s3_pcm_active());
    CHECK(input ? samples > 10000 : audio_model.audible > 200);
    s3_pcm_close();
    audio_model.period = 3;
    drain();
    owner = "player";
}

/* `ms` of the runtime's turns. The sound may not fail, and the app keeps it. */
static void hidden(unsigned ms, unsigned volume, bool pcm)
{
    for (unsigned from = now; now - from < ms;) {
        int delay = s3_voice_step(now, volume);
        CHECK(delay != S3_SPEAKER_ERROR);
        CHECK_EQ(s3_pcm_active(), pcm);
        now += delay > 0 ? (unsigned)delay : delay ? 4 : 1;
    }
}

/* The app draws and adds what fits, `frames` times. How often it was taken. */
static unsigned played(unsigned frames, unsigned volume)
{
    int16_t block[184];
    memset(block, 1, sizeof block);
    unsigned taken = 0;
    while (frames--) {
        taken += os_replay(block, 184);
        hidden(16, volume, true);
    }
    return taken;
}

/* The lock hides an app that plays, so it draws nothing and adds no samples.
 * That is silence and not a failure: the speaker rests and the app keeps it. */
static void behind_lock(const char *app, bool game)
{
    setup(true);
    audio_model.period = 3;
    s3_voice_close();
    owner = app;
    CHECK(os_voice(OS_SPEAKER));
    CHECK(played(60, 5) > 20 && audio_model.audible > 20);
    hidden(70000, 5, true);
    CHECK(!s3_pcm_queued() && !started && !s3_speaker_pending());
    /* A timer rings meanwhile. */
    unsigned heard = audio_model.audible;
    os_tone(880, 400);
    hidden(200, 5, true);
    CHECK(started && audio_model.audible > heard);
    /* A long write to flash: the ring runs dry, and the DMA stops with an error. */
    audio_model.period = 0;
    for (unsigned i = 0; i <= S3_BUFFERS; ++i)
        retire();
    now += 200;
    int delay = 0;
    for (unsigned i = 0; i < 1000 && delay >= 0; ++i, now += 2)
        delay = s3_voice_step(now, 5);
    CHECK_EQ(delay, S3_SPEAKER_ERROR);
    CHECK(s3_pcm_active() && !started);
    memset(&audio_model, 0, sizeof audio_model);
    audio_model.period = 3;
    hidden(1000, 5, true);
    /* After the PIN it goes on. */
    CHECK(played(60, 5) > 20 && audio_model.audible > 20);
    hidden(2000, 5, true);
    if (game) { /* Muted behind the lock with Fn+M, and loud again later. */
        hidden(1000, 0, true);
        CHECK(played(60, 0) == 60 && !started);
        heard = audio_model.audible;
        CHECK(played(60, 5) > 20 && audio_model.audible > heard + 20);
    }
    s3_pcm_close();
    drain();
    owner = "player";
}

/* The same for an app with notes, its key held for the whole time or let go. */
static void notes_behind_lock(bool held)
{
    static const uint8_t chord[] = {60, 64, 67};
    setup(true);
    audio_model.period = 3;
    s3_voice_close();
    CHECK(os_notes(chord, 3, OS_SAW));
    hidden(500, 5, false);
    unsigned heard = audio_model.audible;
    CHECK(started && heard > 20);
    if (!held)
        CHECK(os_notes(NULL, 0, OS_SAW));
    hidden(70000, 5, false);
    CHECK_EQ(s3_notes_sound(), held);
    CHECK_EQ(started, held);
    CHECK(!held || audio_model.audible > heard + 1000);
    CHECK(os_notes(chord, 2, OS_SAW));
    heard = audio_model.audible;
    hidden(500, 5, false);
    CHECK(s3_notes_sound() && audio_model.audible > heard + 20);
    CHECK(os_notes(NULL, 0, OS_SAW));
    s3_notes_close();
    drain();
}

int main(void)
{
    run(false);
    run(true);
    faults();
    package_audio();
    busy_frames("recorder", false, false);
    busy_frames("recorder", true, false);
    busy_frames("gameboy", false, true);
    busy_frames("nes", false, true);
    busy_frames("p8", false, true);
    notes();
    behind_lock("gameboy", true);
    behind_lock("nes", true);
    behind_lock("p8", true);
    behind_lock("video", true);
    behind_lock("recorder", false);
    notes_behind_lock(false);
    notes_behind_lock(true);
    music(false);
    music(true);
    work_memory(false, "cbr128");
    work_memory(true, "lsf24vbr");
    TEST_END();
}
