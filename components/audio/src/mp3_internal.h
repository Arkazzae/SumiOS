/* Shared by the parts of the MP3 decoder.
 *
 * Spectral values are Q25 from requantization to the IMDCT, subband samples and the synthesis
 * buffer Q23, so full scale is 1 << 25 and 1 << 23. Real streams stay below 1.7. Requantization
 * keeps values within MP3_LIMIT, and each transform cuts its input to 4.0, so that no step can
 * overflow whatever the stream holds. */
#pragma once

#include <stdint.h>

#include "audio/mp3.h"

#define MP3_LIMIT (4 << 25)

typedef struct {
    uint16_t start; /* In mp3_huff. */
    uint8_t bits;   /* Of the first lookup, 0 for no codes. */
    uint8_t linbits;
} mp3_huff_t;

extern const uint16_t mp3_huff[2148];
extern const mp3_huff_t mp3_huff_tables[32];
extern const uint16_t mp3_count1a;
extern const uint8_t mp3_bands[9][35];
extern const int32_t mp3_pow43_small[16];
extern const int32_t mp3_pow43[241];
extern const int32_t mp3_window_d[264];
extern const int32_t mp3_imdct_pre[18];
extern const int32_t mp3_imdct_post[16];
extern const int32_t mp3_dft9[6];
extern const int32_t mp3_dct6[36];
extern const int32_t mp3_imdct_window[120];
extern const int32_t mp3_alias[16];
extern const int32_t mp3_dct32_k[31];
extern const int32_t mp3_intensity[14];
extern const int32_t mp3_quarter[4];
extern const int32_t mp3_third[3];

/* a * b >> 32: one instruction on the ESP32-S3. */
static inline int32_t mp3_mulsh(int32_t a, int32_t b)
{
    return (int32_t)((int64_t)a * b >> 32);
}

/* a * b >> 31, but for the lowest bit: b is a factor below 1 in Q31. Two instructions. */
static inline int32_t mp3_mul31(int32_t a, int32_t b)
{
    return mp3_mulsh(a, b) * 2;
}

/* The two kinds of block of the hybrid filter bank. Each turns the 18 spectral values of one
 * subband into 18 subband samples in place and keeps the second half of its output in `overlap` for
 * the next granule. `window` is one of the long windows in mp3_imdct_window. The short one reads
 * its three windows of six values interleaved, x[3k + w]. */
void mp3_imdct36(int32_t *x, int32_t *overlap, const int32_t *window);
void mp3_imdct12(int32_t *x, int32_t *overlap);

/* The synthesis buffer `v` has 32 rows of MP3_SLOTS blocks.
 *
 * Matrixing: the 32 subband samples x[0], x[18], ... x[558] become a new block, v[k * MP3_SLOTS +
 * slot] for k = 0 to 31. */
void mp3_dct32(int32_t *v, int slot, const int32_t *x);

/* Windowing: 32 output samples from the 16 blocks from `slot` on, newest first. Writes pcm[0],
 * pcm[stride], ... pcm[31 * stride], rounded and saturated. */
void mp3_window(int16_t *pcm, int stride, const int32_t *v, int slot);

typedef struct {
    uint8_t version;  /* 0 for MPEG-1, 1 for MPEG-2, 2 for MPEG-2.5. */
    uint8_t rate;     /* Index into the band table, 0 to 8. */
    uint8_t channels; /* 1 or 2. */
    uint8_t mode;     /* 1 for joint stereo. */
    uint8_t mode_ext; /* Bit 1 middle/side, bit 0 intensity. */
    uint8_t crc;      /* 2 when a checksum follows the header. */
    uint16_t size;    /* Of the whole frame, in bytes. */
} mp3_frame_t;

/* Decodes the frame at `frame`, which holds f->size bytes, into pcm. Returns false when it is
 * broken. */
bool mp3_layer3(mp3_t *m, const mp3_frame_t *f, const uint8_t *frame, int16_t *pcm);
