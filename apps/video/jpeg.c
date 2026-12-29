#include "jpeg.h"
#include <string.h>

/* Baseline sequential JPEG, one interleaved YCbCr scan, no restart markers.
 * Keep the tables in the app, and just the current 16 x 16 tile on its way
 * to RGB565. The SD file and every image in it may be damaged. */
static int word(const uint8_t *p)
{
    return p[0] * 256 + p[1];
}

static bool tables(jpeg_t *j, const uint8_t *p, int n, int marker)
{
    while (n > 0) {
        int id = *p++;
        n--;
        if (marker == 0xdb) {
            if (id > 1 || n < 64 || memchr(p, 0, 64))
                return false;
            j->q[id] = p;
            p += 64;
            n -= 64;
            continue;
        }
        if (n < 16 || (id & ~0x11))
            return false;
        codes_t *h = &j->codes[id >> 4][id & 1];
        h->symbols = p + 16;
        int code = 0, count = 0;
        memset(h->quick, 0, sizeof h->quick);
        for (int k = 1; k <= 16; k++) {
            int length = p[k - 1];
            code *= 2;
            if (code + length >= (1 << k) || count + length > 256 || count + length > n - 16)
                return false;
            h->base[k - 1] = count - code;
            h->limit[k - 1] = code + length;
            if (k <= 8) {
                for (int a = 0; a < length; a++) {
                    int start = (code + a) << (8 - k);
                    uint16_t item = k * 256 + h->symbols[count + a];
                    for (int b = 0; b < (1 << (8 - k)); b++)
                        h->quick[start + b] = item;
                }
            }
            code += length;
            count += length;
        }
        if (!count)
            return false;
        p += 16 + count;
        n -= 16 + count;
    }
    return true;
}

static bool header(jpeg_t *j)
{
    int chroma = -1;
    j->q[0] = j->q[1] = NULL;
    for (int k = 0; k < 2; k++)
        j->codes[0][k].symbols = j->codes[1][k].symbols = NULL;
    while (j->end - j->at >= 4) {
        if (*j->at++ != 0xff)
            return false;
        int tag = *j->at++, length = word(j->at);
        if (length < 2 || length > j->end - j->at)
            return false;
        const uint8_t *p = j->at + 2;
        int n = length - 2;
        j->at += length;
        if (tag == 0xdb || tag == 0xc4) {
            if (!tables(j, p, n, tag))
                return false;
        } else if (tag == 0xc0) {
            if (chroma >= 0 || n != 15 || p[0] != 8 || word(p + 1) != HEIGHT ||
                word(p + 3) != WIDTH || p[5] != 3 || p[6] != 1 || p[7] != 0x22 || p[8] != 0 ||
                p[9] != 2 || p[10] != 0x11 || p[11] > 1 || p[12] != 3 || p[13] != 0x11 ||
                p[14] != p[11])
                return false;
            chroma = p[11];
        } else if (tag == 0xda) {
            static const uint8_t scan[] = {3, 1, 0, 2, 0x11, 3, 0x11, 0, 63, 0};
            if (!chroma)
                j->q[1] = j->q[0];
            return chroma >= 0 && n == sizeof scan && !memcmp(p, scan, n) && j->q[0] && j->q[1] &&
                   j->codes[0][0].symbols && j->codes[0][1].symbols && j->codes[1][0].symbols &&
                   j->codes[1][1].symbols;
        } else if (tag != 0xfe && (tag < 0xe0 || tag > 0xef))
            return false;
    }
    return false;
}

/* Leave EOI outside the bit reader. A short final code may have fewer than
 * eight bits left, so pad the lookup only, never the number of bits consumed. */
static inline void refill(jpeg_t *j)
{
    while (j->have <= 24 && j->at < j->end) {
        unsigned b = *j->at++;
        if (b == 255 && (j->at == j->end || *j->at++ != 0)) {
            j->at = j->end;
            j->have = 0;
            return;
        }
        j->bits = (j->bits << 8) | b;
        j->have += 8;
    }
}

static inline int symbol(jpeg_t *j, const codes_t *h)
{
    if (j->have < 16)
        refill(j);
    unsigned bits = j->have >= 16 ? j->bits >> (j->have - 16) : j->bits << (16 - j->have);
    bits &= 65535;
    int entry = h->quick[bits >> 8];
    if (entry && j->have >= (unsigned)(entry >> 8)) {
        j->have -= entry >> 8;
        return entry & 255;
    }
    for (int k = 9; k <= 16 && (unsigned)k <= j->have; k++) {
        int code = bits >> (16 - k);
        if (code < h->limit[k - 1]) {
            j->have -= k;
            return h->symbols[code + h->base[k - 1]];
        }
    }
    return -1;
}

static inline int amplitude(jpeg_t *j, unsigned n)
{
    if (!n)
        return 0;
    if (j->have < n) {
        refill(j);
        if (j->have < n)
            return 65536;
    }
    j->have -= n;
    int v = (j->bits >> j->have) & ((1u << n) - 1);
    return 2 * v < (1 << n) ? v + 1 - (1 << n) : v;
}

static inline int clip(int v)
{
    return (unsigned)v < 256 ? v : v < 0 ? 0 : 255;
}

/* One 8-point inverse cosine transform. The even part is shared by
 * mirrored outputs. Coefficients are bounded to 2048, the first pass
 * removes 8 fractional bits, leaving headroom in signed 32-bit products. */
static inline void pass(const int *x, int *out, int stride, int shift)
{
    int a = (x[0] + x[4]) * 724 + (1 << (shift - 1));
    int b = (x[0] - x[4]) * 724 + (1 << (shift - 1));
    int c = x[2] * 946 + x[6] * 392;
    int d = x[2] * 392 - x[6] * 946;
    int e = x[1] * 1004 + x[3] * 851 + x[5] * 569 + x[7] * 200;
    int f = x[1] * 851 - x[3] * 200 - x[5] * 1004 - x[7] * 569;
    int g = x[1] * 569 - x[3] * 1004 + x[5] * 200 + x[7] * 851;
    int h = x[1] * 200 - x[3] * 569 + x[5] * 851 - x[7] * 1004;
    out[0] = (a + c + e) >> shift;
    out[stride] = (b + d + f) >> shift;
    out[2 * stride] = (b - d + g) >> shift;
    out[3 * stride] = (a - c + h) >> shift;
    out[4 * stride] = (a - c - h) >> shift;
    out[5 * stride] = (b - d - g) >> shift;
    out[6 * stride] = (b + d - f) >> shift;
    out[7 * stride] = (a + c - e) >> shift;
}

static bool block(jpeg_t *j, int component, uint8_t *out)
{
    static const uint8_t order[64] = {
        0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
        41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
        30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
    int table = component != 0;
    int n = symbol(j, &j->codes[0][table]);
    if (n < 0 || n > 11)
        return false;
    const uint8_t *q = j->q[table];
    j->previous[component] += amplitude(j, n);
    int dc = j->previous[component] * q[0];
    if (dc < -2048 || dc > 2048)
        return false;
    int coeff[64] = {dc}, used = 0;
    for (int k = 1; k < 64;) {
        int code = symbol(j, &j->codes[1][table]);
        if (code == 0)
            break;
        if (code == 0xf0) {
            k += 16;
            if (k > 64)
                return false;
            continue;
        }
        if (code < 0 || !(code & 15) || (code & 15) > 10)
            return false;
        k += code >> 4;
        if (k >= 64)
            return false;
        int value = amplitude(j, code & 15) * q[k];
        if (value < -2048 || value > 2048)
            return false;
        used |= 1 << (order[k] / 8);
        coeff[order[k++]] = value;
    }
    if (!used) {
        memset(out, clip(128 + ((dc + 4) >> 3)), 64);
        return true;
    }
    int rows[64], column[8];
    for (int y = 0; y < 8; y++) {
        if (y && !(used & (1 << y))) {
            for (int x = 0; x < 8; x++)
                rows[x * 8 + y] = 0;
        } else
            pass(coeff + y * 8, rows + y, 8, 8);
    }
    for (int x = 0; x < 8; x++) {
        pass(rows + x * 8, column, 1, 14);
        for (int y = 0; y < 8; y++)
            out[y * 8 + x] = clip(128 + column[y]);
    }
    return true;
}

static inline uint16_t color(int y, int r, int g, int b)
{
    return (uint16_t)((clip(y + r) >> 3) << 11 | (clip(y + g) >> 2) << 5 | (clip(y + b) >> 3));
}

bool video_jpeg(jpeg_t *j, const uint8_t *data, size_t size, uint16_t *out, bool thumb)
{
    if (size < 4 || size > JPEG_MAX || word(data) != 0xffd8 || word(data + size - 2) != 0xffd9)
        return false;
    j->at = data + 2;
    j->end = data + size - 2;
    if (!header(j))
        return false;
    memset(j->previous, 0, sizeof j->previous);
    j->bits = j->have = 0;
    for (int top = 0; top < HEIGHT; top += 16)
        for (int left = 0; left < WIDTH; left += 16) {
            for (int i = 0; i < 6; i++)
                if (!block(j, i < 4 ? 0 : i - 3, j->blocks[i]))
                    return false;
            for (int y = 0; y < 16 && top + y < HEIGHT; y += 2) {
                if (thumb && (top + y) % 6)
                    continue;
                for (int x = 0; x < 16; x += 2) {
                    if (thumb && (left + x) % 6)
                        continue;
                    const uint8_t *l = j->blocks[(y >> 3) * 2 + (x >> 3)] + (y & 7) * 8 + (x & 7);
                    int k = y * 4 + x / 2;
                    int cb = j->blocks[4][k] - 128, cr = j->blocks[5][k] - 128;
                    int r = (359 * cr + 128) >> 8, g = (128 - 88 * cb - 183 * cr) >> 8;
                    int b = (454 * cb + 128) >> 8;
                    if (thumb) {
                        out[(top + y) / 6 * THUMB_W + (left + x) / 6] = color(l[0], r, g, b);
                        continue;
                    }
                    uint16_t *p = out + (top + y) * WIDTH + left + x;
                    p[0] = color(l[0], r, g, b);
                    p[1] = color(l[1], r, g, b);
                    if (top + y + 1 < HEIGHT) {
                        p[WIDTH] = color(l[8], r, g, b);
                        p[WIDTH + 1] = color(l[9], r, g, b);
                    }
                }
            }
        }
    return j->at == j->end && j->have < 8;
}
