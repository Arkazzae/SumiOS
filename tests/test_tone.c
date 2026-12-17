/* The tones of the device: the sine, its ramps, how one tone replaces another, and the volume. */
#include <math.h>

#include "../components/board/src/es8311.h"
#include "../components/system/src/synth.h"
#include "test.h"

enum { LONG = SYNTH_RATE };

static int16_t frames[2 * LONG];

/* The largest change from one sample to the next. A full sine at `hz` changes by up to
 * 2 pi hz / rate of its height; a click is a jump well beyond that. */
static int steepest(const int16_t *f, int count)
{
    int most = 0;
    for (int i = 1; i < count; i++) {
        int d = abs(f[2 * i] - f[2 * i - 2]);
        most = d > most ? d : most;
    }
    return most;
}

static int loudest(const int16_t *f, int count)
{
    int most = 0;
    for (int i = 0; i < count; i++)
        most = abs(f[2 * i]) > most ? abs(f[2 * i]) : most;
    return most;
}

static void sine(void)
{
    int worst = 0;
    for (uint32_t phase = 0; phase < 0xffffc000u; phase += 0x4000 * 7) {
        int want = (int)lround(32767 * sin(phase * (2 * M_PI / 4294967296.0)));
        int d = abs(synth_sine(phase) - want);
        worst = d > worst ? d : worst;
    }
    CHECK(worst <= 4); /* -78 dB. */
    CHECK_EQ(synth_sine(0), 0);
    CHECK_EQ(synth_sine(1u << 30), 32767);
    CHECK_EQ(synth_sine(3u << 30), -32767);
}

static void ramps(void)
{
    synth_t s = {0};
    synth_tone(&s, 1000, 100);
    CHECK(synth_fill(&s, frames, 4410));
    CHECK(!synth_fill(&s, frames + 2 * 4410, LONG - 4410));
    CHECK_EQ(frames[0], 0);
    CHECK_EQ(frames[1], frames[0]);
    /* Half the full scale. */
    int peak = loudest(frames, LONG);
    CHECK(peak >= 16300 && peak <= 16384);
    CHECK(steepest(frames, LONG) <= 16384 * 2 * M_PI * 1000 / SYNTH_RATE + 64);
    /* It lasts 100 ms and fades out over the ramp, then it is silent. */
    int end = LONG;
    while (end > 0 && !frames[2 * (end - 1)])
        end--;
    CHECK(end > 4410 && end <= 4410 + SYNTH_RAMP);
    CHECK(!synth_fill(&s, frames, 16));
    CHECK_EQ(loudest(frames, 16), 0);
    /* A tone of 1 ms still starts and ends smoothly. */
    synth_tone(&s, 1000, 1);
    synth_fill(&s, frames, 1000);
    CHECK(loudest(frames, 1000) < 16384 / 4);
    CHECK(steepest(frames, 1000) <= 16384 * 2 * M_PI * 1000 / SYNTH_RATE + 64);
}

static void replacing(void)
{
    synth_t s = {0};
    synth_tone(&s, 440, 1000);
    synth_fill(&s, frames, 2000);
    synth_tone(&s, 3000, 1000);
    synth_fill(&s, frames + 2 * 2000, 2000);
    /* No jump where the new tone takes over: the phase goes on. */
    CHECK(steepest(frames + 2 * 1990, 20) <= 16384 * 2 * M_PI * 3000 / SYNTH_RATE + 64);
    /* Stopping fades out. */
    synth_tone(&s, 0, 0);
    CHECK(!synth_fill(&s, frames, SYNTH_RAMP + 1));
    CHECK(steepest(frames, SYNTH_RAMP) <= 16384 * 2 * M_PI * 3000 / SYNTH_RATE + 64);
    /* Above 20 kHz it stays at 20 kHz. */
    synth_tone(&s, 30000, 10);
    CHECK_EQ(s.step, (uint32_t)((20000ull << 32) / SYNTH_RATE));
    synth_tone(&s, 4000000, 10);
    CHECK_EQ(s.step, (uint32_t)((20000ull << 32) / SYNTH_RATE));
}

static void volume(void)
{
    CHECK_EQ(es8311_volume(0), 0);
    CHECK_EQ(es8311_volume(-3), 0);
    CHECK_EQ(es8311_volume(10), 0xbf);
    CHECK_EQ(es8311_volume(11), 0xbf);
    CHECK_EQ(es8311_volume(1), 0xbf - 72); /* -36 dB. */
    for (int level = 2; level <= 10; level++)
        CHECK_EQ(es8311_volume(level) - es8311_volume(level - 1), 8);
}

int main(void)
{
    sine();
    ramps();
    replacing();
    volume();
    TEST_END();
}
