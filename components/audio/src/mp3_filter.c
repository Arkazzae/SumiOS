/* The hybrid and the synthesis filter banks: the loops that take most of the time. */
#include "mp3_internal.h"

/* sqrt(3) / 2, Q31. */
#define SQRT3_2 1859775393

/* Transforms cut their input to 4.0. Nothing real comes near, and then no step can overflow. */
static int32_t cut(int32_t x, int32_t limit)
{
    return x < -limit ? -limit : x > limit ? limit : x;
}

static inline void dft3(int32_t *re, int32_t *im, int a, int b, int c)
{
    int32_t ur = re[b] + re[c], ui = im[b] + im[c];
    int32_t dr = mp3_mul31(re[b] - re[c], SQRT3_2), di = mp3_mul31(im[b] - im[c], SQRT3_2);
    int32_t mr = re[a] - (ur >> 1), mi = im[a] - (ui >> 1);
    re[a] += ur;
    im[a] += ui;
    re[b] = mr + di;
    im[b] = mi - dr;
    re[c] = mr - di;
    im[c] = mi + dr;
}

/* Multiplies by e^(-i angle), with the cos and sin of the angle in Q31. */
static void rotate(int32_t *re, int32_t *im, int32_t c, int32_t s)
{
    int32_t r = *re, i = *im;
    *re = mp3_mul31(r, c) + mp3_mul31(i, s);
    *im = mp3_mul31(i, c) - mp3_mul31(r, s);
}

/* 9-point DFT as three of 3 points, twiddles, and three more. Output p is at 3 (p % 3) + p / 3. */
static void dft9(int32_t *re, int32_t *im)
{
    for (int n = 0; n < 3; n++)
        dft3(re, im, n, n + 3, n + 6);
    rotate(&re[4], &im[4], mp3_dft9[0], mp3_dft9[1]);
    rotate(&re[7], &im[7], mp3_dft9[2], mp3_dft9[3]);
    rotate(&re[5], &im[5], mp3_dft9[2], mp3_dft9[3]);
    rotate(&re[8], &im[8], mp3_dft9[4], mp3_dft9[5]);
    for (int p = 0; p < 9; p += 3)
        dft3(re, im, p, p + 1, p + 2);
}

/* The 36-point IMDCT is an 18-point DCT-IV, y, unfolded: x[i] is y[i + 9] for i below 9, -y[26 - i]
 * up to 26 and -y[i - 27] after. The DCT-IV takes the pairs x[2n] + i x[17 - 2n] through a 9-point
 * complex DFT, with a rotation before and after. */
void mp3_imdct36(int32_t *x, int32_t *overlap, const int32_t *window)
{
    int32_t re[9], im[9], y[18];
    for (int n = 0; n < 9; n++) {
        re[n] = cut(x[2 * n], 4 << 25);
        im[n] = cut(x[17 - 2 * n], 4 << 25);
        rotate(&re[n], &im[n], mp3_imdct_pre[2 * n], mp3_imdct_pre[2 * n + 1]);
    }
    dft9(re, im);
    for (int a = 0; a < 3; a++) {
        for (int b = 0; b < 3; b++) {
            int p = 3 * a + b, i = 3 * b + a; /* Output p of the DFT is at i. */
            if (p)
                rotate(&re[i], &im[i], mp3_imdct_post[2 * p - 2], mp3_imdct_post[2 * p - 1]);
            y[2 * p] = re[i];
            y[17 - 2 * p] = -im[i];
        }
    }
    for (int i = 0; i < 9; i++) {
        x[i] = overlap[i] + mp3_mulsh(y[i + 9], window[i]);
        x[9 + i] = overlap[9 + i] - mp3_mulsh(y[17 - i], window[9 + i]);
        overlap[i] = -mp3_mulsh(y[8 - i], window[18 + i]);
        overlap[9 + i] = -mp3_mulsh(y[i], window[27 + i]);
    }
}

/* Three 12-point IMDCTs, each a 6-point DCT-IV unfolded like the long one, overlapped at 6, 12 and
 * 18 of the 36 samples. */
void mp3_imdct12(int32_t *x, int32_t *overlap)
{
    int32_t z[36] = {0}, in[18];
    for (int i = 0; i < 18; i++)
        in[i] = cut(x[i], 4 << 25);
    for (int w = 0; w < 3; w++) {
        int32_t y[6];
        for (int j = 0; j < 6; j++) {
            y[j] = 0;
            for (int k = 0; k < 6; k++)
                y[j] += mp3_mul31(in[3 * k + w], mp3_dct6[6 * j + k]);
        }
        for (int i = 0; i < 12; i++) {
            int32_t v = i < 3 ? y[i + 3] : i < 9 ? -y[8 - i] : -y[i - 9];
            z[6 + 6 * w + i] += mp3_mulsh(v, mp3_imdct_window[108 + i]);
        }
    }
    for (int i = 0; i < 18; i++) {
        x[i] = overlap[i] + z[i];
        overlap[i] = z[18 + i];
    }
}

static int32_t mul27(int32_t a, int32_t b)
{
    return (int32_t)((int64_t)a * b >> 27);
}

/* A step of Lee's algorithm on each group of n: sums and scaled differences of mirrored values. */
static inline void split(const int32_t *s, int32_t *d, int n, const int32_t *k)
{
    for (int o = 0; o < 32; o += n) {
        for (int i = 0; i < n / 2; i++) {
            int32_t a = s[o + i], b = s[o + n - 1 - i];
            d[o + i] = a + b;
            d[o + n / 2 + i] = mul27(a - b, k[i]);
        }
    }
}

/* Its inverse: the outputs of the two halves interleaved, each odd one the sum of two. */
static inline void merge(const int32_t *s, int32_t *d, int n)
{
    for (int o = 0; o < 32; o += n) {
        for (int i = 0; i < n / 2 - 1; i++) {
            d[o + 2 * i] = s[o + i];
            d[o + 2 * i + 1] = s[o + n / 2 + i] + s[o + n / 2 + i + 1];
        }
        d[o + n - 2] = s[o + n / 2 - 1];
        d[o + n - 1] = s[o + n - 1];
    }
}

/* V[i] of ISO/IEC 11172-3 is a 32-point DCT-II of the subband samples, X, read with the symmetry
 * of the cosines: block t of the window needs only X[0] to X[31]. Computed by Lee's algorithm. */
void mp3_dct32(int32_t *v, int slot, const int32_t *x)
{
    int32_t a[32], b[32];
    for (int i = 0; i < 32; i++)
        a[i] = cut(x[18 * i], 4 << 23);
    split(a, b, 32, mp3_dct32_k);
    split(b, a, 16, mp3_dct32_k + 16);
    split(a, b, 8, mp3_dct32_k + 24);
    split(b, a, 4, mp3_dct32_k + 28);
    split(a, b, 2, mp3_dct32_k + 30);
    merge(b, a, 2);
    merge(a, b, 4);
    merge(b, a, 8);
    merge(a, b, 16);
    merge(b, a, 32);
    for (int i = 0; i < 32; i++)
        v[i * MP3_SLOTS + slot] = a[i];
}

/* Q21 to 16 bits. Each product is half a step too small on average: `n` is the number of products
 * added less the number subtracted, and n / 2 gives that back. */
static int16_t output(int32_t a, int n)
{
    a = (a + n / 2 + 32) >> 6;
    return (int16_t)(a < -32768 ? -32768 : a > 32767 ? 32767 : a);
}

/* Sample j of ISO/IEC 11172-3 is the sum over taps i of D[32i + j] times V[(i & 1) 32 + j] of block
 * t - i. With V written as X, sample j reads X[16 + j] in even taps and X[16 - j] in odd ones, and
 * sample 32 - j reads the same values. The window is odd around 256, so both use the same 16
 * coefficients. */
void mp3_window(int16_t *pcm, int stride, const int32_t *v, int slot)
{
    const int32_t *d = mp3_window_d, *r = v + 16 * MP3_SLOTS + slot;
    int32_t a = 0;
    for (int m = 0; m < 8; m++)
        a += mp3_mulsh(d[m], r[2 * m]) - mp3_mulsh(d[8 + m], r[2 * m + 1]);
    pcm[0] = output(a, 0);

    for (int j = 1; j < 16; j++) {
        const int32_t *r1 = v + (16 + j) * MP3_SLOTS + slot, *r2 = v + (16 - j) * MP3_SLOTS + slot;
        int32_t b = 0;
        d += 16;
        a = 0;
        for (int m = 0; m < 8; m++) {
            int32_t e = r1[2 * m], o = r2[2 * m + 1];
            a += mp3_mulsh(d[m], e) - mp3_mulsh(d[8 + m], o);
            b += mp3_mulsh(d[15 - m], e) + mp3_mulsh(d[7 - m], o);
        }
        pcm[j * stride] = output(a, 0);
        pcm[(32 - j) * stride] = output(b, 16);
    }

    d += 16;
    r = v + slot;
    a = 0;
    for (int m = 0; m < 8; m++)
        a -= mp3_mulsh(d[m], r[2 * m + 1]);
    pcm[16 * stride] = output(a, -8);
}
