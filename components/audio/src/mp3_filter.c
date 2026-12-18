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

/* V[i] of ISO/IEC 11172-3 is a 32-point DCT-II of the subband samples, X, read with the symmetry
 * of the cosines: block t of the window needs only X[0] to X[31]. Computed by Lee's algorithm, as
 * straight code written by tools/mp3/dct32.py. */
void mp3_dct32(int32_t *v, int slot, const int32_t *x)
{
    const int32_t *k = mp3_dct32_k;
    int32_t a0 = cut(x[0], 4 << 23), a31 = cut(x[558], 4 << 23);
    int32_t b0 = a0 + a31, b16 = mul27(a0 - a31, k[0]);
    int32_t a1 = cut(x[18], 4 << 23), a30 = cut(x[540], 4 << 23);
    int32_t b1 = a1 + a30, b17 = mul27(a1 - a30, k[1]);
    int32_t a2 = cut(x[36], 4 << 23), a29 = cut(x[522], 4 << 23);
    int32_t b2 = a2 + a29, b18 = mul27(a2 - a29, k[2]);
    int32_t a3 = cut(x[54], 4 << 23), a28 = cut(x[504], 4 << 23);
    int32_t b3 = a3 + a28, b19 = mul27(a3 - a28, k[3]);
    int32_t a4 = cut(x[72], 4 << 23), a27 = cut(x[486], 4 << 23);
    int32_t b4 = a4 + a27, b20 = mul27(a4 - a27, k[4]);
    int32_t a5 = cut(x[90], 4 << 23), a26 = cut(x[468], 4 << 23);
    int32_t b5 = a5 + a26, b21 = mul27(a5 - a26, k[5]);
    int32_t a6 = cut(x[108], 4 << 23), a25 = cut(x[450], 4 << 23);
    int32_t b6 = a6 + a25, b22 = mul27(a6 - a25, k[6]);
    int32_t a7 = cut(x[126], 4 << 23), a24 = cut(x[432], 4 << 23);
    int32_t b7 = a7 + a24, b23 = mul27(a7 - a24, k[7]);
    int32_t a8 = cut(x[144], 4 << 23), a23 = cut(x[414], 4 << 23);
    int32_t b8 = a8 + a23, b24 = mul27(a8 - a23, k[8]);
    int32_t a9 = cut(x[162], 4 << 23), a22 = cut(x[396], 4 << 23);
    int32_t b9 = a9 + a22, b25 = mul27(a9 - a22, k[9]);
    int32_t a10 = cut(x[180], 4 << 23), a21 = cut(x[378], 4 << 23);
    int32_t b10 = a10 + a21, b26 = mul27(a10 - a21, k[10]);
    int32_t a11 = cut(x[198], 4 << 23), a20 = cut(x[360], 4 << 23);
    int32_t b11 = a11 + a20, b27 = mul27(a11 - a20, k[11]);
    int32_t a12 = cut(x[216], 4 << 23), a19 = cut(x[342], 4 << 23);
    int32_t b12 = a12 + a19, b28 = mul27(a12 - a19, k[12]);
    int32_t a13 = cut(x[234], 4 << 23), a18 = cut(x[324], 4 << 23);
    int32_t b13 = a13 + a18, b29 = mul27(a13 - a18, k[13]);
    int32_t a14 = cut(x[252], 4 << 23), a17 = cut(x[306], 4 << 23);
    int32_t b14 = a14 + a17, b30 = mul27(a14 - a17, k[14]);
    int32_t a15 = cut(x[270], 4 << 23), a16 = cut(x[288], 4 << 23);
    int32_t b15 = a15 + a16, b31 = mul27(a15 - a16, k[15]);
    int32_t c0 = b0 + b15, c8 = mul27(b0 - b15, k[16]);
    int32_t c1 = b1 + b14, c9 = mul27(b1 - b14, k[17]);
    int32_t c2 = b2 + b13, c10 = mul27(b2 - b13, k[18]);
    int32_t c3 = b3 + b12, c11 = mul27(b3 - b12, k[19]);
    int32_t c4 = b4 + b11, c12 = mul27(b4 - b11, k[20]);
    int32_t c5 = b5 + b10, c13 = mul27(b5 - b10, k[21]);
    int32_t c6 = b6 + b9, c14 = mul27(b6 - b9, k[22]);
    int32_t c7 = b7 + b8, c15 = mul27(b7 - b8, k[23]);
    int32_t d0 = c0 + c7, d4 = mul27(c0 - c7, k[24]);
    int32_t d1 = c1 + c6, d5 = mul27(c1 - c6, k[25]);
    int32_t d2 = c2 + c5, d6 = mul27(c2 - c5, k[26]);
    int32_t d3 = c3 + c4, d7 = mul27(c3 - c4, k[27]);
    int32_t e0 = d0 + d3, e2 = mul27(d0 - d3, k[28]);
    int32_t e1 = d1 + d2, e3 = mul27(d1 - d2, k[29]);
    int32_t f0 = e0 + e1, f1 = mul27(e0 - e1, k[30]);
    int32_t f2 = e2 + e3, f3 = mul27(e2 - e3, k[30]);
    int32_t g1 = f2 + f3;
    int32_t e4 = d4 + d7, e6 = mul27(d4 - d7, k[28]);
    int32_t e5 = d5 + d6, e7 = mul27(d5 - d6, k[29]);
    int32_t f4 = e4 + e5, f5 = mul27(e4 - e5, k[30]);
    int32_t f6 = e6 + e7, f7 = mul27(e6 - e7, k[30]);
    int32_t g5 = f6 + f7;
    int32_t h1 = f4 + g5;
    int32_t h3 = g5 + f5;
    int32_t h5 = f5 + f7;
    int32_t d8 = c8 + c15, d12 = mul27(c8 - c15, k[24]);
    int32_t d9 = c9 + c14, d13 = mul27(c9 - c14, k[25]);
    int32_t d10 = c10 + c13, d14 = mul27(c10 - c13, k[26]);
    int32_t d11 = c11 + c12, d15 = mul27(c11 - c12, k[27]);
    int32_t e8 = d8 + d11, e10 = mul27(d8 - d11, k[28]);
    int32_t e9 = d9 + d10, e11 = mul27(d9 - d10, k[29]);
    int32_t f8 = e8 + e9, f9 = mul27(e8 - e9, k[30]);
    int32_t f10 = e10 + e11, f11 = mul27(e10 - e11, k[30]);
    int32_t g9 = f10 + f11;
    int32_t e12 = d12 + d15, e14 = mul27(d12 - d15, k[28]);
    int32_t e13 = d13 + d14, e15 = mul27(d13 - d14, k[29]);
    int32_t f12 = e12 + e13, f13 = mul27(e12 - e13, k[30]);
    int32_t f14 = e14 + e15, f15 = mul27(e14 - e15, k[30]);
    int32_t g13 = f14 + f15;
    int32_t h9 = f12 + g13;
    int32_t h11 = g13 + f13;
    int32_t h13 = f13 + f15;
    int32_t m1 = f8 + h9;
    int32_t m3 = h9 + g9;
    int32_t m5 = g9 + h11;
    int32_t m7 = h11 + f9;
    int32_t m9 = f9 + h13;
    int32_t m11 = h13 + f11;
    int32_t m13 = f11 + f15;
    int32_t c16 = b16 + b31, c24 = mul27(b16 - b31, k[16]);
    int32_t c17 = b17 + b30, c25 = mul27(b17 - b30, k[17]);
    int32_t c18 = b18 + b29, c26 = mul27(b18 - b29, k[18]);
    int32_t c19 = b19 + b28, c27 = mul27(b19 - b28, k[19]);
    int32_t c20 = b20 + b27, c28 = mul27(b20 - b27, k[20]);
    int32_t c21 = b21 + b26, c29 = mul27(b21 - b26, k[21]);
    int32_t c22 = b22 + b25, c30 = mul27(b22 - b25, k[22]);
    int32_t c23 = b23 + b24, c31 = mul27(b23 - b24, k[23]);
    int32_t d16 = c16 + c23, d20 = mul27(c16 - c23, k[24]);
    int32_t d17 = c17 + c22, d21 = mul27(c17 - c22, k[25]);
    int32_t d18 = c18 + c21, d22 = mul27(c18 - c21, k[26]);
    int32_t d19 = c19 + c20, d23 = mul27(c19 - c20, k[27]);
    int32_t e16 = d16 + d19, e18 = mul27(d16 - d19, k[28]);
    int32_t e17 = d17 + d18, e19 = mul27(d17 - d18, k[29]);
    int32_t f16 = e16 + e17, f17 = mul27(e16 - e17, k[30]);
    int32_t f18 = e18 + e19, f19 = mul27(e18 - e19, k[30]);
    int32_t g17 = f18 + f19;
    int32_t e20 = d20 + d23, e22 = mul27(d20 - d23, k[28]);
    int32_t e21 = d21 + d22, e23 = mul27(d21 - d22, k[29]);
    int32_t f20 = e20 + e21, f21 = mul27(e20 - e21, k[30]);
    int32_t f22 = e22 + e23, f23 = mul27(e22 - e23, k[30]);
    int32_t g21 = f22 + f23;
    int32_t h17 = f20 + g21;
    int32_t h19 = g21 + f21;
    int32_t h21 = f21 + f23;
    int32_t d24 = c24 + c31, d28 = mul27(c24 - c31, k[24]);
    int32_t d25 = c25 + c30, d29 = mul27(c25 - c30, k[25]);
    int32_t d26 = c26 + c29, d30 = mul27(c26 - c29, k[26]);
    int32_t d27 = c27 + c28, d31 = mul27(c27 - c28, k[27]);
    int32_t e24 = d24 + d27, e26 = mul27(d24 - d27, k[28]);
    int32_t e25 = d25 + d26, e27 = mul27(d25 - d26, k[29]);
    int32_t f24 = e24 + e25, f25 = mul27(e24 - e25, k[30]);
    int32_t f26 = e26 + e27, f27 = mul27(e26 - e27, k[30]);
    int32_t g25 = f26 + f27;
    int32_t e28 = d28 + d31, e30 = mul27(d28 - d31, k[28]);
    int32_t e29 = d29 + d30, e31 = mul27(d29 - d30, k[29]);
    int32_t f28 = e28 + e29, f29 = mul27(e28 - e29, k[30]);
    int32_t f30 = e30 + e31, f31 = mul27(e30 - e31, k[30]);
    int32_t g29 = f30 + f31;
    int32_t h25 = f28 + g29;
    int32_t h27 = g29 + f29;
    int32_t h29 = f29 + f31;
    int32_t m17 = f24 + h25;
    int32_t m19 = h25 + g25;
    int32_t m21 = g25 + h27;
    int32_t m23 = h27 + f25;
    int32_t m25 = f25 + h29;
    int32_t m27 = h29 + f27;
    int32_t m29 = f27 + f31;
    v += slot;
    v[0 * MP3_SLOTS] = f0;
    v[1 * MP3_SLOTS] = f16 + m17;
    v[2 * MP3_SLOTS] = m1;
    v[3 * MP3_SLOTS] = m17 + h17;
    v[4 * MP3_SLOTS] = h1;
    v[5 * MP3_SLOTS] = h17 + m19;
    v[6 * MP3_SLOTS] = m3;
    v[7 * MP3_SLOTS] = m19 + g17;
    v[8 * MP3_SLOTS] = g1;
    v[9 * MP3_SLOTS] = g17 + m21;
    v[10 * MP3_SLOTS] = m5;
    v[11 * MP3_SLOTS] = m21 + h19;
    v[12 * MP3_SLOTS] = h3;
    v[13 * MP3_SLOTS] = h19 + m23;
    v[14 * MP3_SLOTS] = m7;
    v[15 * MP3_SLOTS] = m23 + f17;
    v[16 * MP3_SLOTS] = f1;
    v[17 * MP3_SLOTS] = f17 + m25;
    v[18 * MP3_SLOTS] = m9;
    v[19 * MP3_SLOTS] = m25 + h21;
    v[20 * MP3_SLOTS] = h5;
    v[21 * MP3_SLOTS] = h21 + m27;
    v[22 * MP3_SLOTS] = m11;
    v[23 * MP3_SLOTS] = m27 + f19;
    v[24 * MP3_SLOTS] = f3;
    v[25 * MP3_SLOTS] = f19 + m29;
    v[26 * MP3_SLOTS] = m13;
    v[27 * MP3_SLOTS] = m29 + f23;
    v[28 * MP3_SLOTS] = f7;
    v[29 * MP3_SLOTS] = f23 + f31;
    v[30 * MP3_SLOTS] = f15;
    v[31 * MP3_SLOTS] = f31;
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
 * coefficients. Pairs m and 7 - m of taps use the same four of them, so each is read once. */
void mp3_window(int16_t *pcm, const int32_t *v, int slot)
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
#pragma GCC unroll 4
        for (int m = 0; m < 4; m++) {
            int32_t p = d[m], q = d[15 - m], x = r1[2 * m];
            a += mp3_mulsh(p, x);
            b += mp3_mulsh(q, x);
            x = r2[15 - 2 * m];
            a -= mp3_mulsh(q, x);
            b += mp3_mulsh(p, x);
            p = d[8 + m];
            q = d[7 - m];
            x = r2[2 * m + 1];
            a -= mp3_mulsh(p, x);
            b += mp3_mulsh(q, x);
            x = r1[14 - 2 * m];
            a += mp3_mulsh(q, x);
            b += mp3_mulsh(p, x);
        }
        pcm[j] = output(a, 0);
        pcm[32 - j] = output(b, 16);
    }

    d += 16;
    r = v + slot;
    a = 0;
    for (int m = 0; m < 8; m++)
        a -= mp3_mulsh(d[m], r[2 * m + 1]);
    pcm[16] = output(a, -8);
}
