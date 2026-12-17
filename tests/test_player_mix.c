/* Tones over music, ducking and the ramps of pause and resume. */
#include <string.h>

#include "player/mix.h"
#include "test.h"

enum { N = 2000 };

static void fill(int16_t *s, int16_t v)
{
    for (int i = 0; i < N; i++)
        s[i] = v;
}

/* No step between two samples larger than one step of the gain. */
static bool smooth(const int16_t *s, int from, int to, int level)
{
    for (int i = from + 1; i < to; i++)
        if (abs(s[i] - s[i - 1]) > level * PLAYER_FADE / PLAYER_FULL + 1)
            return false;
    return true;
}

int main(void)
{
    static int16_t music[N], tone[N], copy[N];
    player_mix_t m = {PLAYER_FULL};

    for (int i = 0; i < N; i++)
        music[i] = copy[i] = (int16_t)(i * 37);
    player_mix(&m, music, NULL, N, true);
    CHECK(!memcmp(music, copy, sizeof music)); /* Untouched while nothing happens. */

    fill(music, 20000);
    player_mix(&m, music, NULL, N, false); /* Pause. */
    CHECK(smooth(music, 0, N, 20000));
    CHECK(music[254] > 0);
    CHECK_EQ(music[255], 0);
    CHECK_EQ(music[N - 1], 0);
    CHECK_EQ(m.gain, 0);

    fill(music, -20000);
    player_mix(&m, music, NULL, 100, true); /* Resume, in pieces. */
    player_mix(&m, music + 100, NULL, N - 100, true);
    CHECK(smooth(music, 0, N, 20000));
    CHECK_EQ(music[0], -79);
    CHECK_EQ(music[255], -20000);
    CHECK_EQ(music[N - 1], -20000);

    /* A tone: the music goes down to a quarter, and the sum never wraps. */
    fill(music, 30000);
    fill(tone, 30000);
    player_mix(&m, music, tone, N, true);
    CHECK_EQ(music[0], 32767);
    CHECK_EQ(m.gain, PLAYER_DUCK);
    fill(music, -30000);
    fill(tone, -1000);
    player_mix(&m, music, tone, N, true);
    CHECK_EQ(music[0], -7500 - 1000);
    fill(music, -32768);
    fill(tone, -32768);
    player_mix(&m, music, tone, N, true);
    CHECK_EQ(music[N - 1], -32768);

    /* The tone ends: the music comes back without a jump. */
    fill(music, 16000);
    player_mix(&m, music, NULL, N, true);
    CHECK(smooth(music, 0, N, 16000));
    CHECK_EQ(music[0], 4000 + 62);
    CHECK_EQ(music[N - 1], 16000);

    /* Paused with a tone: only the tone is heard. */
    player_mix(&m, music, NULL, N, false);
    fill(music, 12345);
    fill(tone, 77);
    player_mix(&m, music, tone, N, false);
    CHECK_EQ(music[0], 77);
    CHECK_EQ(music[N - 1], 77);
    TEST_END();
}
