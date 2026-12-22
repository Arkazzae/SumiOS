/* No physical input or output. All events must be supplied by the test. */
#include "stage/internal.h"
#include "stage/stage.h"
#include <stdio.h>
#include <string.h>
static const int16_t *pcm;
static size_t available, replayed;
static int voice, transport;
static unsigned ir, last;
static uint8_t report[8];
static char peer[33];
static int16_t turn[3];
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
    bool listener = stage_is("tuner") || stage_is("spectrum");
    if (!stage_is("recorder") && !(listener && mode != OS_SPEAKER))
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
bool os_hid(int mode)
{
    if (!stage_is("keyboard"))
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
    *out = (os_hid_t){.code = -1, .failed = !stage_is("keyboard"), .online = transport && peer[0]};
    if (out->online)
        strcpy(out->peer, peer);
}
bool os_hid_send(unsigned id, const uint8_t *bytes, size_t size)
{
    if (!transport || !*peer || !bytes || !((id == 1 && size == 8) || (id == 2 && size == 4)))
        return false;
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
    if (!stage_is("keyboard"))
        return false;
    memcpy(xyz, turn, sizeof turn);
    return true;
}
