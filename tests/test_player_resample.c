/* Changing the rate of the sound, against exact resampling of sines. */
#include <math.h>
#include <string.h>

#include "player/resample.h"
#include "test.h"

static double i0(double x)
{
    double sum = 1, term = 1;
    for (int k = 1; k < 40; k++) {
        term *= (x / 2 / k) * (x / 2 / k);
        sum += term;
    }
    return sum;
}

static void test_taps(void)
{
    for (int p = 0; p <= PLAYER_PHASES; p++) {
        double h[PLAYER_TAPS], total = 0;
        for (int k = 0; k < PLAYER_TAPS; k++) {
            double t = k - 3 - (double)p / PLAYER_PHASES, x = t / 4;
            double sinc = t == 0 ? 1 : sin(M_PI * t) / (M_PI * t);
            h[k] = sinc * i0(5 * sqrt(fmax(0, 1 - x * x))) / i0(5);
            total += h[k];
        }
        int q[PLAYER_TAPS], sum = 0, big = 0;
        for (int k = 0; k < PLAYER_TAPS; k++) {
            q[k] = (int)lround(h[k] / total * 16384);
            sum += q[k];
            big = abs(q[k]) > abs(q[big]) ? k : big;
        }
        q[big] += 16384 - sum;
        for (int k = 0; k < PLAYER_TAPS; k++)
            CHECK_EQ(player_taps[p][k], q[k]);
    }
}

enum { IN = 4000, OUT = 4000 * 6 };
static int16_t in[2 * IN], whole[OUT], pieces[OUT];

static size_t run(uint32_t rate, unsigned channels, int16_t *out, uint32_t seed)
{
    player_rate_t r;
    player_rate_start(&r, rate);
    size_t used = 0, made = 0;
    while (used < IN && made < OUT) {
        seed = seed * 1103515245 + 12345;
        size_t frames = seed ? (seed >> 16) % 700 : IN, room = seed ? (seed >> 8) % 500 : OUT, n;
        frames = frames < IN - used ? frames : IN - used;
        room = room < OUT - made ? room : OUT - made;
        used += player_resample(&r, in + used * channels, frames, channels, out + made, room, &n);
        made += n;
    }
    return made;
}

/* Signal to error in dB against the sine at the time of each output sample. */
static double quality(uint32_t rate, double f)
{
    for (int i = 0; i < IN; i++)
        in[i] = (int16_t)lround(16000 * sin(2 * M_PI * f * i / rate));
    size_t made = run(rate, 1, whole, 0);
    double signal = 0, error = 0;
    for (size_t i = 100; i + 100 < made; i++) {
        double want = 16000 * sin(2 * M_PI * f * i / PLAYER_RATE);
        signal += want * want;
        error += (whole[i] - want) * (whole[i] - want);
    }
    return 10 * log10(signal / error);
}

static void test_quality(void)
{
    static const uint32_t rates[] = {8000, 11025, 12000, 16000, 22050, 24000, 32000, 48000};
    for (size_t i = 0; i < sizeof rates / sizeof *rates; i++) {
        double low = quality(rates[i], rates[i] * 0.05), mid = quality(rates[i], rates[i] * 0.2);
        double high = quality(rates[i], rates[i] * 0.35);
        if (low < 50 || mid < 42 || high < 25)
            printf("%u Hz: %.1f %.1f %.1f dB\n", (unsigned)rates[i], low, mid, high);
        CHECK(low >= 50 && mid >= 42 && high >= 25);
    }
}

/* The same output however input and room are cut, also in stereo and at full scale. */
static void test_pieces(void)
{
    static const uint32_t rates[] = {8000, 24000, 32000, 44100, 48000};
    uint32_t seed = 1;
    for (size_t i = 0; i < sizeof rates / sizeof *rates; i++)
        for (unsigned channels = 1; channels <= 2; channels++) {
            for (int k = 0; k < IN * 2; k++) {
                seed = seed * 1103515245 + 12345;
                in[k] = k & 64 ? 32767 : seed & 1 ? -32768 : (int16_t)(seed >> 16);
            }
            size_t made = run(rates[i], channels, whole, 0);
            /* The last four samples wait for the ones after them. */
            size_t want = (size_t)((uint64_t)(IN - 4) * PLAYER_RATE / rates[i]);
            CHECK(made >= want && made <= want + 1 + (rates[i] == PLAYER_RATE) * 4);
            for (uint32_t s = 1; s < 20; s++) {
                CHECK_EQ(run(rates[i], channels, pieces, s), made);
                CHECK(!memcmp(whole, pieces, made * sizeof *whole));
            }
        }
}

static void test_same_rate(void)
{
    int16_t out[4];
    size_t made;
    player_rate_t r;
    player_rate_start(&r, PLAYER_RATE);
    in[0] = 100, in[1] = -300, in[2] = 32767, in[3] = 32767, in[4] = -32768, in[5] = -32767;
    CHECK_EQ(player_resample(&r, in, 3, 2, out, 2, &made), 2);
    CHECK_EQ(made, 2);
    CHECK_EQ(out[0], -100);
    CHECK_EQ(out[1], 32767);
    CHECK_EQ(player_resample(&r, in, 3, 1, out, 4, &made), 3);
    CHECK_EQ(out[2], 32767);

    /* A constant stays exactly the same at every other rate. */
    player_rate_start(&r, 32000);
    for (int i = 0; i < 100; i++)
        in[i] = -1234;
    int16_t many[200];
    CHECK_EQ(player_resample(&r, in, 100, 1, many, 200, &made), 100);
    for (size_t i = 8; i < made; i++) /* After the zeros before the start. */
        CHECK_EQ(many[i], -1234);
}

int main(void)
{
    test_taps();
    test_quality();
    test_pieces();
    test_same_rate();
    TEST_END();
}
