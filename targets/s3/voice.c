/* Short voice memos on microSD. Only an explicit press starts the ADC.
 * The current recording has no name until the complete WAV is saved. */
#include "voice.h"
#include "board/audio.h"
#include "bus.h"
#include "card/blocks.h"
#include "card/files.h"
#include "es8311.h"
#include "i2s.h"
#include "keys.h"
#include "pcm.h"
#include "speaker.h"
#include <string.h>

enum {
    HEADER = 44, LAST_NUMBER = 9999, BLOCK = S3_FRAMES * 2,
    WARMUP = (AUDIO_RATE / 2 + S3_FRAMES - 1) / S3_FRAMES,
    LIMIT = (5 * 60 * AUDIO_RATE / S3_FRAMES) * BLOCK
};

_Static_assert(AUDIO_RATE == 44100 && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__, "PCM layout");
/* After es8311_charge, or alone when the bias stands. The end takes back only the ADC. */
static const es8311_write_t listen[] = {
    {ES_CLOCK, 0xba, 0}, /* ADC only. */
    {ES_CLOCK_FACTORS, 0x18, 0}, {0x0a, 0x0c, 0}, /* 16-bit Philips output. */
    {0x0e, 0x02, 0}, {0x14, 0x18, 0}, /* 24 dB PGA. */
    {0x17, 0xbf, 0}, {0x1c, 0x6a, 0},
};
enum { WAKE = ES_CHARGE_COUNT + sizeof listen / sizeof *listen };

static struct {
    voice_t ui;
    os_folder_t *root;
    os_file_t *file;
    uint32_t bytes, length, last, wrote, wait;
    unsigned next, skip;
    bool mic, began;
} memo;

const voice_t *s3_voice(void) { return &memo.ui; }

bool s3_voice_capture(void)
{
    return memo.ui.state == VOICE_RECORDING || memo.ui.state == VOICE_STARTING;
}

bool s3_voice_pending(void)
{
    return memo.ui.state == VOICE_SCAN || s3_voice_capture() || s3_pcm_input() ||
           memo.ui.state == VOICE_PLAY || s3_speaker_pending();
}

static bool put(uint8_t reg, uint8_t value)
{
    return s3_bus_write(ES_ADDRESS, reg, &value, 1);
}

/* A finished block of a package's microphone: for nobody during the warm-up,
 * then for the queue, which has room. */
static void keep(const int16_t *samples)
{
    if (memo.next == WAKE) {
        if (memo.skip)
            --memo.skip;
        else
            s3_pcm_push(samples);
    }
    s3_rx_release();
}

/* While the card is busy, from below the app's file calls. Only moves
 * blocks: the codec, a fault and an overrun wait for record(). The built-in
 * recorder writes to the card with a block in its hands, so it is left out. */
void blocks_meanwhile(void)
{
    const int16_t *samples;
    if (!memo.mic || !s3_pcm_input())
        return;
    for (unsigned i = 0; i < S3_BUFFERS && !s3_pcm_full() && s3_rx_take(&samples) > 0; ++i) {
        keep(samples);
        memo.began = false; /* The ring may be empty at the next step. */
    }
}

bool s3_voice_input_start(void)
{
    if (memo.mic || !s3_rx_start())
        return false;
    memo.mic = true;
    memo.next = s3_codec_first();
    memo.wait = 0;
    memo.began = false;
    memo.skip = WARMUP;
    return true;
}

bool s3_voice_input_stop(void)
{
    if (!memo.mic)
        return true;
    bool ok = put(0x0e, 0x6a);
    s3_rx_stop();
    memo.mic = false;
    return ok;
}

static void stop(enum voice_state state)
{
    if (!s3_voice_input_stop() && state != VOICE_CLOSED)
        state = VOICE_AUDIO_ERROR;
    if (memo.file)
        os_close(memo.file); /* Unpublished writer is discarded. */
    if (memo.root)
        os_folder_close(memo.root);
    memo.root = NULL;
    memo.file = NULL;
    s3_files_release();
    memo.ui.state = state;
    memo.ui.seconds = 0;
}

void s3_voice_close(void)
{
    stop(VOICE_CLOSED);
}

void s3_voice_open(void)
{
    memo.ui = (voice_t){.state = VOICE_SCAN, .path = "/VOIC0000.WAV"};
    memo.root = os_folder_open("/");
    if (!memo.root)
        stop(VOICE_CARD_ERROR);
}

static void path(unsigned number)
{
    for (unsigned i = 0; i < 4; ++i) {
        memo.ui.path[8 - i] = '0' + number % 10;
        number /= 10;
    }
}

static void scan(void)
{
    os_entry_t e;
    if (!os_folder_next(memo.root, &e)) {
        bool ok = os_error() == OS_OK;
        path(memo.ui.number);
        stop(ok ? VOICE_READY : VOICE_CARD_ERROR);
        return;
    }
    if (e.folder || strlen(e.name) != 12)
        return;
    unsigned number = 0;
    for (unsigned i = 0; i < 12; ++i) {
        char c = e.name[i];
        if (i >= 4 && i < 8) {
            if (c < '0' || c > '9')
                return;
            number = number * 10 + c - '0';
        } else if ((c >= 'a' && c <= 'z' ? c - 32 : c) != memo.ui.path[1 + i]) {
            return;
        }
    }
    if (number > memo.ui.number)
        memo.ui.number = number;
}

static void header(uint8_t h[HEADER], uint32_t bytes)
{
    /* RIFF PCM, 44100 Hz, mono, 16 bits, 88200 bytes/s. */
    static const uint8_t base[HEADER] = {
        'R','I','F','F', 0,0,0,0, 'W','A','V','E', 'f','m','t',' ',
        16,0,0,0, 1,0, 1,0, 0x44,0xac,0,0, 0x88,0x58,1,0,
        2,0, 16,0, 'd','a','t','a', 0,0,0,0
    };
    uint32_t riff = bytes + HEADER - 8;
    memcpy(h, base, HEADER);
    memcpy(h + 4, &riff, 4);
    memcpy(h + 40, &bytes, 4);
}

static void save(void)
{
    if (!s3_voice_input_stop()) {
        stop(VOICE_AUDIO_ERROR);
        return;
    }
    uint8_t h[HEADER];
    header(h, memo.bytes);
    if (!os_seek(memo.file, 0) || !os_write(memo.file, h, HEADER)) {
        stop(VOICE_CARD_ERROR);
        return;
    }
    path(memo.ui.number + 1);
    bool ok = s3_temp_finish(memo.file, memo.ui.path);
    memo.file = NULL;
    if (ok)
        ++memo.ui.number;
    stop(ok ? VOICE_READY : VOICE_CARD_ERROR);
}

static void play(void)
{
    os_entry_t e;
    uint8_t h[HEADER], read[HEADER];
    if (!os_look(memo.ui.path, &e) || e.folder || !(memo.file = os_open(memo.ui.path, OS_READ))) {
        stop(VOICE_CARD_ERROR);
        return;
    }
    memo.bytes = 0;
    memo.length = e.size - HEADER;
    header(h, memo.length);
    if (e.size <= HEADER || memo.length > LIMIT || memo.length % BLOCK ||
        os_read(memo.file, read, HEADER) != HEADER || memcmp(h, read, HEADER)) {
        stop(VOICE_FORMAT_ERROR);
        return;
    }
    memo.ui.state = VOICE_PLAY;
}

void s3_voice_output(int16_t *samples)
{
    if (memo.ui.state != VOICE_PLAY || os_read(memo.file, samples, BLOCK) != BLOCK) {
        memset(samples, 0, BLOCK);
        stop(VOICE_CARD_ERROR);
        return;
    }
    memo.bytes += BLOCK;
    memo.ui.seconds = memo.bytes / (2 * AUDIO_RATE);
    if (memo.bytes == memo.length)
        stop(VOICE_READY);
}

bool s3_voice_key(unsigned key)
{
    enum voice_state state = memo.ui.state;
    if (key == S3_KEY_ESC) {
        if (state == VOICE_PLAY || state == VOICE_PAUSED || s3_voice_capture())
            stop(VOICE_READY);
        else
            s3_voice_close();
    } else if (state == VOICE_READY && (key == 'r' || key == 'R')) {
        memo.ui.state = memo.ui.number == LAST_NUMBER ? VOICE_FULL : VOICE_STARTING;
    } else if (key == S3_KEY_ENTER) {
        if (state == VOICE_READY && memo.ui.number)
            play();
        else if (state == VOICE_PLAY)
            memo.ui.state = VOICE_PAUSED;
        else if (state == VOICE_PAUSED)
            memo.ui.state = VOICE_PLAY;
        else if (state == VOICE_RECORDING && memo.bytes)
            save();
        else if (state >= VOICE_CARD_ERROR)
            s3_voice_open();
        else
            return false;
    } else {
        return false;
    }
    return true;
}

static int input_failure(void)
{
    /* A package owns its open files and what it has not read yet. Only stop
     * the device in that case. */
    if (s3_pcm_input())
        s3_pcm_fail();
    else
        stop(VOICE_AUDIO_ERROR);
    return S3_SILENT;
}

/* Nobody took the blocks for a whole ring. A listener goes on with the newest
 * sound, without what waits from before the gap, and in the warm-up nothing is
 * lost. A recording would have a gap. The codec keeps its registers. */
static bool restart(void)
{
    if (!s3_rx_overrun() || !(s3_pcm_newest() || memo.next < WAKE || memo.skip))
        return false;
    s3_pcm_clear();
    s3_rx_stop();
    memo.began = false;
    memo.mic = s3_rx_start(); /* Without its clock the codec cannot be told to stop. */
    return memo.mic;
}

static int record(uint32_t now)
{
    if (!memo.mic) {
        uint8_t h[HEADER] = {0};
        memo.file = s3_temp_open();
        if (!memo.file || !os_write(memo.file, h, HEADER)) {
            stop(VOICE_CARD_ERROR);
            return S3_SILENT;
        }
        if (!s3_voice_input_start())
            return input_failure();
        memo.bytes = 0;
        return 0;
    }
    if (!memo.began)
        memo.last = now;
    memo.began = true;
    /* Catch up after a package draw without holding the scheduler through
     * multiple SD writes in the built-in recorder. */
    bool package = s3_pcm_input();
    unsigned limit = package ? S3_BUFFERS : 1;
    int slot;
    do {
        const int16_t *samples;
        if (package && s3_pcm_full() && !s3_rx_overrun()) {
            /* The ring holds the next blocks until the app has read some. */
            memo.last = now;
            slot = 0;
            break;
        }
        slot = s3_rx_take(&samples);
        if (slot < 0 && package && restart()) {
            slot = 0;
            break;
        }
        if (slot < 0 || (!slot && now - memo.last > 60))
            return input_failure();
        if (!slot)
            break;
        memo.last = now;
        if (package) {
            keep(samples);
            continue;
        }
        if (memo.next == WAKE) {
            if (memo.skip) {
                --memo.skip;
            } else {
                if (!os_write(memo.file, samples, BLOCK)) {
                    stop(VOICE_CARD_ERROR);
                    return S3_SILENT;
                }
                memo.ui.state = VOICE_RECORDING;
                memo.bytes += BLOCK;
                memo.ui.seconds = memo.bytes / (2 * AUDIO_RATE);
                if (memo.bytes == LIMIT) {
                    save();
                    return S3_SILENT;
                }
            }
        }
        s3_rx_release();
    } while (--limit);
    if (memo.next < WAKE && now - memo.wrote >= memo.wait) {
        unsigned n = memo.next++;
        const es8311_write_t *op = n < ES_CHARGE_COUNT ? &es8311_charge[n]
                                                       : &listen[n - ES_CHARGE_COUNT];
        if (!put(op->reg, op->value))
            return input_failure();
        memo.wrote = now;
        memo.wait = op->wait_ms ? op->wait_ms + 1u : 0;
        return 0;
    }
    return slot ? 0 : 1;
}

int s3_voice_step(uint32_t now, unsigned volume)
{
    if (s3_pcm_input() || (s3_voice_capture() && (memo.mic || !s3_speaker_pending())))
        return record(now);
    if (memo.ui.state == VOICE_SCAN)
        scan();
    if (!volume && memo.ui.state == VOICE_PLAY)
        stop(VOICE_MUTED);
    /* A game or a film runs on in silence. A recording has nothing else to give. */
    if (!volume && s3_pcm_wait())
        s3_pcm_close();
    else if (!volume)
        s3_pcm_clear();
    int delay = s3_speaker_step(now, volume);
    if (delay == S3_SPEAKER_ERROR && s3_pcm_active())
        s3_pcm_close();
    if (delay == S3_SPEAKER_ERROR && memo.ui.state == VOICE_PLAY)
        stop(VOICE_AUDIO_ERROR);
    if (memo.ui.state == VOICE_SCAN || (delay < 0 && s3_voice_capture()))
        return 0;
    return delay;
}
