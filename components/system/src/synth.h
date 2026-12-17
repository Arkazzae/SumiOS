/* The sine of os_tone, with ramps of 5.8 ms at both ends so that it starts and stops without a
 * click. Pure, so it is tested on a computer. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    SYNTH_RATE = 44100,
    SYNTH_RAMP = 256,     /* Samples from silence to full. */
    SYNTH_HZ_MAX = 20000, /* Below half the rate, so it does not fold back. */
};

typedef struct {
    uint32_t phase, step; /* A whole turn is 2^32. */
    uint32_t left;        /* Samples until the tone fades out. */
    uint32_t gain;        /* 0 to SYNTH_RAMP. */
} synth_t;

/* A quarter of a sine in 65 steps, 32767 at the top: 130 bytes. */
static const int16_t synth_quarter[65] = {
    0,     804,   1608,  2410,  3212,  4011,  4808,  5602,  6393,  7179,  7962,  8739,  9512,
    10278, 11039, 11793, 12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530, 18204, 18868,
    19519, 20159, 20787, 21403, 22005, 22594, 23170, 23731, 24279, 24811, 25329, 25832, 26319,
    26790, 27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956, 30273, 30571, 30852, 31113,
    31356, 31580, 31785, 31971, 32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757, 32767,
};

/* Between -32767 and 32767, in straight lines between the steps of the table. */
static inline int synth_sine(uint32_t phase)
{
    unsigned x = phase >> 14 & 0xffff, quadrant = phase >> 30;
    if (quadrant & 1)
        x = 0x10000 - x; /* Up to 0x10000, the top of the table. */
    unsigned i = x >> 10, f = x & 1023;
    int v = f ? synth_quarter[i] + ((synth_quarter[i + 1] - synth_quarter[i]) * (int)f >> 10)
              : synth_quarter[i];
    return quadrant & 2 ? -v : v;
}

/* Replaces the tone. The phase and the gain go on, so the change makes no click. 0 for either
 * fades out. */
static inline void synth_tone(synth_t *s, unsigned hz, unsigned ms)
{
    hz = hz < SYNTH_HZ_MAX ? hz : SYNTH_HZ_MAX;
    s->step = (uint32_t)(((uint64_t)hz << 32) / SYNTH_RATE);
    s->left = hz ? (uint32_t)((uint64_t)ms * SYNTH_RATE / 1000) : 0;
}

/* `count` frames of two equal channels at half the full scale. False once it is silent. */
static inline bool synth_fill(synth_t *s, int16_t *frames, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (s->left) {
            s->left--;
            s->gain += s->gain < SYNTH_RAMP;
        } else {
            s->gain -= s->gain > 0;
        }
        int v = synth_sine(s->phase) * (int)s->gain >> 9;
        frames[2 * i] = frames[2 * i + 1] = (int16_t)v;
        s->phase += s->step;
    }
    return s->gain || s->left;
}
