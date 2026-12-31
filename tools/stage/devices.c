/* No physical input or output. All events must be supplied by the test. */
#include "stage/internal.h"
#include "stage/stage.h"
#include <stdio.h>
#include <string.h>
static const int16_t *pcm;
static size_t available, replayed;
static int voice, transport, refusals;
static bool no_bluetooth, no_usb, no_sushi;
/* The keyboard reports that the computer got, as a ring: the oldest go first. */
enum { SENT = 1 << 16 };
static uint8_t sent[SENT][8];
static unsigned sent_first, sent_count;
static unsigned ir, last;
static uint8_t report[8];
static char peer[33];
static int16_t turn[3];
static uint8_t notes[OS_NOTES_MAX];
static int note_count;
static os_wave_t note_wave;
void stage_mic(const int16_t *samples, size_t count)
{
    pcm = samples;
    available = count;
}
size_t stage_replayed(void)
{
    return replayed;
}
int stage_voice(void)
{
    return voice;
}
bool os_voice(int mode)
{
    bool player = stage_is("gameboy") || stage_is("nes") || stage_is("p8") ||
                  stage_is("pce") || stage_is("sms") || stage_is("video");
    bool listener = stage_is("tuner") || stage_is("spectrum");
    if (mode < OS_VOICE_OFF || mode > OS_SPEAKER)
        return false;
    if (!stage_is("recorder") && !(listener && mode != OS_SPEAKER) &&
        !(player && mode != OS_MICROPHONE))
        return false;
    if (mode == OS_MICROPHONE && note_count)
        return false;
    voice = mode;
    if (mode == OS_SPEAKER)
        replayed = 0;
    if (mode == OS_VOICE_OFF)
        stage_mic(NULL, 0);
    return true;
}
size_t os_record(int16_t *samples, size_t count)
{
    if (voice != OS_MICROPHONE || !pcm || count > 512)
        return 0;
    if (available < count)
        count = available;
    memcpy(samples, pcm, count * 2);
    pcm += count;
    available -= count;
    return count;
}
bool os_replay(const int16_t *samples, size_t count)
{
    if (voice != OS_SPEAKER || !samples || count > 512)
        return false;
    replayed += count;
    return true;
}
/* Music that plays, starts or waits for the network, and the microphone, end the notes. */
static bool sound_taken(void)
{
    os_playing_t p;
    return voice || (stage_playing(&p) && (p.state == OS_STARTING || p.state == OS_PLAYING ||
                                           p.state == OS_WAITING));
}
int stage_notes(uint8_t out[OS_NOTES_MAX], os_wave_t *wave)
{
    if (!stage_is_open() || sound_taken())
        note_count = 0;
    if (out)
        memcpy(out, notes, (size_t)note_count);
    if (wave)
        *wave = note_wave;
    return note_count;
}
bool os_notes(const uint8_t *down, int count, os_wave_t wave)
{
    if (count < 0 || count > OS_NOTES_MAX || (count && !down) || (unsigned)wave > OS_SAW)
        return false;
    for (int i = 0; i < count; i++)
        if (down[i] > 127 || memchr(down, down[i], (size_t)i))
            return false;
    if (sound_taken()) {
        note_count = 0;
        return false;
    }
    if (count)
        memcpy(notes, down, (size_t)count);
    note_count = count;
    note_wave = wave;
    return true;
}
bool os_ir(uint8_t address, uint8_t command, bool samsung)
{
    if (!stage_is("remote"))
        return false;
    ir = command + ((unsigned)address << 8) + ((unsigned)samsung << 16);
    return true;
}
unsigned stage_ir(void)
{
    unsigned code = ir;
    ir = 0;
    return code;
}
void stage_sushi(bool allowed)
{
    no_sushi = !allowed;
}
bool stage_is_sushi(void)
{
    return !no_sushi && stage_is("sushi");
}
void stage_hid_ways(bool bluetooth, bool usb)
{
    no_bluetooth = !bluetooth;
    no_usb = !usb;
}
void stage_hid_refuse(int n)
{
    refusals = n;
}
static void arrives(const uint8_t bytes[8])
{
    memcpy(sent[(sent_first + sent_count) % SENT], bytes, 8);
    if (sent_count < SENT)
        sent_count++;
    else
        sent_first = (sent_first + 1) % SENT;
}
bool stage_hid_next(uint8_t bytes[8])
{
    if (!sent_count)
        return false;
    memcpy(bytes, sent[sent_first], 8);
    sent_first = (sent_first + 1) % SENT;
    sent_count--;
    return true;
}
static bool typist(void)
{
    return stage_is("keyboard") || stage_is_sushi();
}
bool os_hid(int mode)
{
    if (!typist()) {
        transport = OS_HID_OFF; /* The test gave the app another id. */
        return false;
    }
    if (mode != transport) {
        /* The system lets the keys go before it leaves a computer. */
        static const uint8_t up[8];
        if (transport && *peer && sent_count && memcmp(sent[(sent_first + sent_count - 1) % SENT], up, 8))
            arrives(up);
        transport = OS_HID_OFF;
    }
    if (mode < OS_HID_OFF || mode > OS_HID_USB || (mode == OS_HID_BLE && no_bluetooth) ||
        (mode == OS_HID_USB && no_usb))
        return false;
    transport = mode;
    return true;
}
void stage_peer(const char *name)
{
    snprintf(peer, sizeof peer, "%s", name ? name : "");
}
void os_hid_state(os_hid_t *out)
{
    *out = (os_hid_t){.code = -1, .failed = !typist() || !transport,
                       .online = typist() && transport && peer[0]};
    if (out->online)
        strcpy(out->peer, peer);
}
bool os_hid_send(unsigned id, const uint8_t *bytes, size_t size)
{
    if (!transport || !*peer || !bytes ||
        !((id == 1 && size == 8 && typist()) || (id == 2 && size == 4 && stage_is("keyboard"))))
        return false;
    if (refusals > 0) {
        refusals--;
        return false;
    }
    if (id == 1)
        arrives(bytes);
    last = id;
    memset(report, 0, sizeof report);
    memcpy(report, bytes, size);
    return true;
}
unsigned stage_report(uint8_t bytes[8])
{
    memcpy(bytes, report, 8);
    return last;
}
void stage_turn(int16_t x, int16_t y, int16_t z)
{
    turn[0] = x;
    turn[1] = y;
    turn[2] = z;
}
bool os_turn(int16_t xyz[3])
{
    os_tilt_t sample;
    if (!xyz || (!stage_is("keyboard") && !stage_is("nightsky")) || !os_tilt(&sample))
        return false;
    memcpy(xyz, turn, sizeof turn);
    return true;
}
