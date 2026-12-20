/* YIN with a fixed comparison window and a three-point interpolation.
 * The cumulative mean suppresses octaves and unvoiced noise. */
#pragma once
#include <stdint.h>
enum { WIN = 1024, LAG = 180 };
static inline float fundamental(const int16_t *samples, int rate)
{
    int lo = 32767, hi = -32768;
    for (int i = 0; i < WIN; i++) {
        if (samples[i] < lo)
            lo = samples[i];
        if (samples[i] > hi)
            hi = samples[i];
    }
    if (hi - lo < 120)
        return 0;
    float diff[LAG + 1] = {1}, sum = 0;
    for (int lag = 1; lag <= LAG; lag++) {
        float energy = 0;
        for (int i = 0; i < WIN - LAG; i++) {
            int d = (int)samples[i] - samples[i + lag];
            energy += (float)d * (float)d;
        }
        sum += energy;
        diff[lag] = sum > 0 ? energy * lag / sum : 1;
        int k = lag - 1;
        if (k < 20 || diff[k] > 0.14f || diff[k] > diff[lag] || diff[k] > diff[k - 1])
            continue;
        float delta = diff[k - 1] + diff[k + 1] - 2 * diff[k];
        float offset = delta > 0 ? 0.5f * (diff[k - 1] - diff[k + 1]) / delta : 0;
        return rate / (k + offset);
    }
    return 0;
}
