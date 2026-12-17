#include "player/mix.h"

#include <string.h>

static inline int16_t clamp(int32_t v)
{
    v = v > -32768 ? v : -32768;
    return (int16_t)(v < 32767 ? v : 32767);
}

void player_mix(player_mix_t *m, int16_t *music, const int16_t *tone, size_t n, bool sounds)
{
    int32_t g = m->gain, target = !sounds ? 0 : tone ? PLAYER_DUCK : PLAYER_FULL;
    size_t i = 0;
    for (; i < n && g != target; i++) {
        g += g < target ? PLAYER_FADE : -PLAYER_FADE;
        music[i] = clamp((music[i] * g >> 15) + (tone ? tone[i] : 0));
    }
    m->gain = g;
    if (i == n || (g == PLAYER_FULL && !tone))
        return;
    if (!g) {
        if (tone)
            memcpy(music + i, tone + i, (n - i) * sizeof *music);
        else
            memset(music + i, 0, (n - i) * sizeof *music);
        return;
    }
    for (; i < n; i++)
        music[i] = clamp((music[i] * g >> 15) + tone[i]);
}
