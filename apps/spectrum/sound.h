/* From samples to the loudness of every frequency, and the loudest tone among them. */
#pragma once
#include "sumios/devices.h"
#include <math.h>
#include <stdint.h>

/* POINTS samples give BINS frequencies, 10.8 Hz apart. */
enum { POINTS = 1024, BINS = POINTS / 2, QUARTER = POINTS / 4, SINES = 3 * QUARTER + 1 };
/* Hum below 160 Hz is not a tone, and noise under 1.5 % of full scale is quiet. */
enum { TONE_FROM = 15 };
#define TONE_LEAST 0.015f

/* Three quarters of a sine in POINTS steps a turn, so that the cosine starts at QUARTER. */
static inline void make_sines(float *sines)
{
    for (int i = 0; i < SINES; i++)
        sines[i] = sinf(6.283185307f * i / POINTS);
}

/* The samples are a ring that starts at `from`. Leaves the size of every frequency in the first
 * BINS of `work`, which has POINTS places: a sine of full scale gives 1.
 *
 * The even samples are the real parts and the odd ones the imaginary parts of BINS complex numbers.
 * Their transform is the sum of two, which the symmetry takes apart. */
static inline void transform(const int16_t *samples, int from, const float *sines, float *work)
{
    const float *cosines = sines + QUARTER;
    /* A Hann window, and the order that the transform needs: the bits of the place turned round. */
    for (int i = 0, to = 0; i < BINS; i++) {
        for (int k = 0; k < 2; k++) {
            int n = 2 * i + k;
            float window = 0.5f - 0.5f * cosines[n <= BINS ? n : POINTS - n];
            work[2 * to + k] = samples[(from + n) % POINTS] * window;
        }
        int bit = BINS / 2;
        for (; to & bit; bit /= 2)
            to ^= bit;
        to ^= bit;
    }
    for (int half = 1; half < BINS; half *= 2) {
        int turn = BINS / half;
        for (int k = 0; k < half; k++) {
            float c = cosines[k * turn], s = sines[k * turn];
            for (int i = 2 * k; i < POINTS; i += 4 * half) {
                float *a = work + i, *b = a + 2 * half;
                float re = b[0] * c + b[1] * s, im = b[1] * c - b[0] * s;
                b[0] = a[0] - re;
                b[1] = a[1] - im;
                a[0] += re;
                a[1] += im;
            }
        }
    }
    const float scale = 1.0f / (32768 * (POINTS / 4));
    work[0] = fabsf(work[0] + work[1]) * scale;
    for (int i = 1; i <= BINS / 2; i++) {
        float *a = work + 2 * i, *b = work + 2 * (BINS - i);
        float even_re = (a[0] + b[0]) / 2, even_im = (a[1] - b[1]) / 2;
        float odd_re = (a[1] + b[1]) / 2, odd_im = (b[0] - a[0]) / 2;
        float re = odd_re * cosines[i] + odd_im * sines[i];
        float im = odd_im * cosines[i] - odd_re * sines[i];
        a[0] = sqrtf((even_re + re) * (even_re + re) + (even_im + im) * (even_im + im)) * scale;
        b[0] = sqrtf((even_re - re) * (even_re - re) + (even_im - im) * (even_im - im)) * scale;
    }
    for (int i = 1; i < BINS; i++)
        work[i] = work[2 * i];
}

/* In Hz, or 0 when it is quiet. A place counts only if it is above both neighbours: the slope of a
 * louder tone below TONE_FROM is not a tone. A parabola through the three finds the middle. */
static inline float loudest(const float *size)
{
    int at = 0;
    float best = TONE_LEAST;
    for (int i = TONE_FROM; i < BINS - 1; i++)
        if (size[i] > best && size[i] >= size[i - 1] && size[i] > size[i + 1]) {
            best = size[i];
            at = i;
        }
    if (!at)
        return 0;
    float before = size[at - 1], after = size[at + 1];
    float middle = at + (before - after) / (2 * (before - 2 * best + after));
    return middle * OS_VOICE_RATE / POINTS;
}
