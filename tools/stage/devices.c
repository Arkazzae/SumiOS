/* No physical input or output. All events must be supplied by the test. */
#include "stage/stage.h"
#include <stdio.h>
#include <string.h>
static const int16_t *pcm;
static size_t available, replayed;
static int voice;
static unsigned ir;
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
    ir = command + ((unsigned)address << 8) + ((unsigned)samsung << 16);
    return true;
}
unsigned stage_ir(void)
{
    unsigned code = ir;
    ir = 0;
    return code;
}
