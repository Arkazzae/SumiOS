/* Boot the interactive image with scripted keys, silent DMA input and
 * a writable FAT32 card in SRAM. No bytes go to a real microphone. */
#include "keys.h"
#include "voice.h"
#include "app.h"
#include "card/apps.h"
#include "desktop.h"
#include "playback.h"
#include "tests/silence.h"
#include "bus.h"
#include "card/files.h"
#include "tests/files_disk.h"
#include "es8311.h"
#include "uart.h"
#include <string.h>

static unsigned adc, dac, calls, state = 1, before, moves;
static uint8_t power, reset;

bool __wrap_s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    if (address != ES_ADDRESS || count != 1)
        return false;
    if (reg == ES_CLOCK) {
        adc += *data == 0xba;
    } else if (reg == ES_DAC_RAMP) { /* Only the start of a sound writes it. */
        ++dac;
    } else if (reg == ES_POWER) {
        power = *data;
    } else if (reg == ES_RESET) {
        reset = *data;
    }
    return true;
}

bool s3_keys_init(void)
{
    files_fixture(true);
    return true;
}

bool s3_button(void) { return false; }
unsigned s3_test_blocks(void);

static bool check(void)
{
    os_entry_t e;
    if (model.fault || model.selected || model.started || !model.writes || power != 0x01 ||
        reset != 0x80 || !os_look("/VOIC0001.WAV", &e) || e.size < 44 + 8 * 512)
        return false;
    uint8_t h[44];
    os_file_t *f = os_open("/VOIC0001.WAV", OS_READ);
    if (!f || os_read(f, h, sizeof h) != sizeof h || !os_close(f))
        return false;
    s3_files_release();
    uint32_t size;
    memcpy(&size, h + 40, 4);
    return !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVEfmt ", 8) &&
           !memcmp(h + 36, "data", 4) && e.size == size + 44;
}

int s3_key_typing(bool typing)
{
    (void)typing;
    if (++calls < 6)
        return 0;
    const voice_t *v = s3_voice();
    if (v->state >= VOICE_CARD_ERROR && state != 15) {
        emit("!voice\n");
        return 0;
    }
    switch (state) {
    case 1: ++state; return S3_KEY_ENTER;
    case 2: ++state; return 'M';
    case 3:
        if (v->state != VOICE_READY)
            return 0;
        if (adc || dac || model.writes || v->number)
            emit("!voice-idle\n");
        ++state;
        return 'R';
    case 4:
        if (v->state != VOICE_RECORDING)
            return 0;
        if (adc != 1 || dac || reset != 0x80)
            emit("!voice-adc\n");
        before = s3_test_blocks();
        ++state;
        return 0;
    case 5:
        if (s3_test_blocks() - before < 9)
            return 0;
        ++state;
        return S3_KEY_ENTER;
    case 6:
        emit(v->state == VOICE_READY && v->number == 1 && check() ?
             "@voice-saved\n" : "!voice-file\n");
        ++state;
        return S3_KEY_ESC;
    case 7: ++state; return 'M';
    case 8:
        if (v->state != VOICE_READY)
            return 0;
        if (v->number != 1)
            emit("!voice-scan\n");
        ++state;
        return S3_KEY_ENTER;
    case 9:
        before = model.reads;
        ++state;
        return 0;
    case 10:
        if (model.reads == before)
            return 0;
        if (v->state != VOICE_PLAY || !dac)
            emit("!voice-play\n");
        before = model.reads;
        calls = 0;
        ++state;
        return S3_KEY_ENTER;
    case 11:
        emit(v->state == VOICE_PAUSED && before == model.reads ?
             "@voice-paused\n" : "!voice-pause\n");
        ++state;
        return S3_KEY_ENTER;
    case 12:
        if (v->state != VOICE_READY)
            return 0;
        emit(model.reads > before ? "@voice-end\n" : "!voice-resume\n");
        ++state;
        return S3_KEY_ENTER;
    case 13:
        if (v->state != VOICE_PLAY)
            emit("!voice-replay\n");
        ++state;
        return S3_KEY_ESC;
    case 14:
        if (v->state != VOICE_READY || model.started)
            emit("!voice-stop\n");
        model.disconnected = true;
        ++state;
        return 'R';
    case 15:
        if (v->state != VOICE_CARD_ERROR)
            return 0;
        model.disconnected = false;
        emit(adc == 1 && check() ? "@voice-offline\n" : "!voice-disconnect\n");
        ++state;
        return S3_KEY_ESC;
    case 16:
        emit(v->state == VOICE_CLOSED ? "@voice-ok\n" : "!voice-exit\n");
        files_fixture(false);
        if (!os_make_folder("/music") || !silent_file("/music/test.mp3", true, 60, 2000))
            emit("!player-file\n");
        s3_files_release();
        ++state;
        return 'M';
    case 17: ++state; return S3_KEY_TAB;
    case 18:
        if (s3_play_scanning())
            return 0;
        if (s3_play->count != 1 || s3_play->state != OS_PAUSED ||
            strcmp(s3_play->title, "test.mp3"))
            emit("!player-list\n");
        ++state;
        return S3_KEY_ENTER;
    case 19:
        if (s3_play->state == OS_STARTING)
            return 0;
        if (s3_play->state != OS_PLAYING)
            emit("!player-start\n");
        ++state;
        return GO_HOME;
    case 20:
        if ((int)moves++ < APPS - START + s3_apps_find("qr"))
            return S3_KEY_RIGHT;
        ++state;
        return 0;
    case 21: ++state; return S3_KEY_ENTER;
    case 22:
        emit(!strcmp(s3_app_id(), "qr") && s3_play->state == OS_PLAYING ?
             "@player-app\n" : "!player-app\n");
        ++state;
        return GO_HOME;
    case 23:
        if (*s3_app_id() || s3_play->state != OS_PLAYING || !model.started)
            emit("!player-close\n");
        ++state;
        return 0;
    case 24:
        if (s3_play->state == OS_PLAYING && s3_play->seconds == 0)
            return 0;
        emit(s3_play->seconds == 1 && s3_play->state == OS_PLAYING ?
             "@player-background\n" : "!player-seconds\n");
        ++state;
        return 0;
    case 25:
        if (s3_play->state == OS_PLAYING)
            return 0;
        emit(s3_play->state == OS_SILENT && !model.started && !model.fault ?
             "@player-end\n" : "!player-end\n");
        ++state;
        return 0;
    default: return 0;
    }
}
