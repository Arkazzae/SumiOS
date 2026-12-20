#include "effects.h"
#include "board/audio.h"
#include "sumios/system.h"
#include "synth.h"

_Static_assert((int)SYNTH_RATE == (int)AUDIO_RATE, "sample rate");

static synth_t effect;

void os_tone(unsigned hz, unsigned ms)
{
    synth_tone(&effect, hz, ms);
}

bool s3_effect_pending(void)
{
    return effect.left || effect.gain;
}

void s3_effect_clear(void)
{
    effect = (synth_t){0};
}

void s3_effect_fill(int16_t *samples, size_t count)
{
    synth_fill(&effect, samples, count);
}

/* Game randomness only. Repeatable frames on both diagnostic targets.
 * The interactive board mixes in the cycle count at the point of use. */
uint32_t os_random(void)
{
    static uint32_t state = 0x613ab917;
    uint32_t x = state;
#if defined(S3_FLASH_STORE) && defined(S3_COLD_BOOT)
    unsigned now;
    __asm__ volatile ("rsr.ccount %0" : "=a"(now));
    x ^= now;
    if (!x)
        x = 1;
#endif
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    state = x;
    return x;
}
