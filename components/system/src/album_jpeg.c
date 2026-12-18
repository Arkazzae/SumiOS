/* Baseline JPEG thumbnails (ITU T.81). Tables refer directly to the response.
 * Decode one minimum coded unit at a time, keeping only the low frequencies
 * for a half-size inverse transform. No allocation proportional to input size. */
#include "album_jpeg.h"

#include <string.h>

typedef struct {
    const uint8_t *quant[4], *dc[2], *ac[2];
    int width, height, h, v, components, interval;
    int q[3], d[3], a[3], predictor[3];
    const uint8_t *at, *end;
    unsigned byte, left;
    uint8_t blocks[6][16];
} jpeg_t;

static int word(const uint8_t *p)
{
    return p[0] * 256 + p[1];
}

static bool tables(jpeg_t *j, int marker, const uint8_t *p, int n)
{
    while (n > 0) {
        int id = *p++;
        n--;
        if (marker == 0xdb) {
            if (id > 3 || n < 64 || memchr(p, 0, 64))
                return false;
            j->quant[id] = p;
            p += 64;
            n -= 64;
        } else {
            if ((id & ~0x11) || n < 16)
                return false;
            int count = 0, free_codes = 1;
            for (int i = 0; i < 16; i++) {
                count += p[i];
                free_codes = 2 * free_codes - p[i];
                if (free_codes <= 0)
                    return false;
            }
            if (!count || count > 256 || n < 16 + count)
                return false;
            (id & 16 ? j->ac : j->dc)[id & 1] = p;
            p += 16 + count;
            n -= 16 + count;
        }
    }
    return true;
}

static bool frame(jpeg_t *j, const uint8_t *p, int n)
{
    if (j->components || n < 6 || p[0] != 8 || (p[5] != 1 && p[5] != 3) ||
        n != 6 + 3 * p[5])
        return false;
    j->components = p[5];
    j->height = word(p + 1);
    j->width = word(p + 3);
    j->h = p[7] >> 4;
    j->v = p[7] & 15;
    for (int i = 0; i < j->components; i++) {
        const uint8_t *c = p + 6 + 3 * i;
        if (c[0] != i + 1 || c[2] > 3 || ((i || j->components == 1) && c[1] != 0x11))
            return false;
        j->q[i] = c[2];
    }
    return j->width && j->height && j->width <= 512 && j->height <= 512 &&
           (j->h == 1 || j->h == 2) && (j->v == 1 || j->v == 2);
}

static bool header(jpeg_t *j)
{
    while (j->end - j->at >= 4) {
        if (*j->at++ != 0xff)
            return false;
        int marker = *j->at++;
        int length = word(j->at);
        if (length < 2 || length > j->end - j->at)
            return false;
        const uint8_t *p = j->at + 2;
        int n = length - 2;
        j->at += length;
        if (marker == 0xdb || marker == 0xc4) {
            if (!tables(j, marker, p, n))
                return false;
        } else if (marker == 0xc0) {
            if (!frame(j, p, n))
                return false;
        } else if (marker == 0xdd && n == 2) {
            j->interval = word(p);
        } else if (marker == 0xda) {
            if (!j->components || n != 4 + 2 * j->components || p[0] != j->components ||
                p[n - 3] || p[n - 2] != 63 || p[n - 1])
                return false;
            for (int i = 0; i < j->components; i++) {
                int id = p[2 + 2 * i];
                if (p[1 + 2 * i] != i + 1 || (id & ~0x11) ||
                    !j->quant[j->q[i]] || !j->dc[id >> 4] || !j->ac[id & 1])
                    return false;
                j->d[i] = id >> 4;
                j->a[i] = id & 1;
            }
            return true;
        } else if (marker != 0xfe && (marker < 0xe0 || marker > 0xef)) {
            return false;
        }
    }
    return false;
}

static int bit(jpeg_t *j)
{
    if (!j->left) {
        if (j->at == j->end)
            return -1;
        j->byte = *j->at++;
        if (j->byte == 0xff && (j->at == j->end || *j->at++ != 0))
            return -1;
        j->left = 8;
    }
    return (j->byte >> --j->left) & 1;
}

/* Index among the remaining canonical Huffman codes of this length. */
static int symbol(jpeg_t *j, const uint8_t *table)
{
    int code = 0, offset = 16;
    for (int i = 0; i < 16; i++) {
        int b = bit(j);
        if (b < 0)
            return -1;
        code = 2 * code + b;
        if (code < table[i])
            return table[offset + code];
        code -= table[i];
        offset += table[i];
    }
    return -1;
}

static bool amplitude(jpeg_t *j, int n, int *out)
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        int b = bit(j);
        if (b < 0)
            return false;
        v = 2 * v + b;
    }
    *out = 2 * v < (1 << n) ? v + 1 - (1 << n) : v;
    return true;
}

static int clip(int v)
{
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static void inverse(const int coeff[16], uint8_t out[16])
{
    /* 1024 C(u) cos((2x+1)u pi/8). Divide by 1024 between passes and
     * account for both factors of 1/2 in the second pass. */
    static const int basis[4][4] = {
        {724, 946, 724, 392}, {724, 392, -724, -946},
        {724, -392, -724, 946}, {724, -946, 724, -392},
    };
    int rows[16];
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            int sum = 0;
            for (int u = 0; u < 4; u++)
                sum += basis[x][u] * coeff[4 * y + u];
            rows[4 * y + x] = sum / 1024;
        }
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) {
            int sum = 0;
            for (int v = 0; v < 4; v++)
                sum += basis[y][v] * rows[4 * v + x];
            out[4 * y + x] = clip((sum + 128 * 4096 + 2048) / 4096);
        }
}

static bool block(jpeg_t *j, int c, uint8_t out[16])
{
    /* Zigzag positions mapping into the top left 4x4, -1 for discarded terms. */
    static const int8_t index4[] = {
        0, 1, 4, 8, 5, 2, 3, 6, 9, 12, -1, 13, 10, 7, -1, -1, -1, 11, 14,
        -1, -1, -1, -1, -1, 15,
    };
    const uint8_t *q = j->quant[j->q[c]];
    int n = symbol(j, j->dc[j->d[c]]), value;
    if (n < 0 || n > 11 || !amplitude(j, n, &value))
        return false;
    j->predictor[c] += value;
    int coeff[16] = {j->predictor[c] * q[0]};
    if (coeff[0] < -2048 || coeff[0] > 2048)
        return false;
    for (int k = 1; k < 64;) {
        int s = symbol(j, j->ac[j->a[c]]);
        if (s < 0)
            return false;
        if (!s)
            break;
        k += s >> 4;
        n = s & 15;
        if (k >= 64 || n > 10 || (!n && s != 0xf0) || !amplitude(j, n, &value))
            return false;
        if (k < (int)sizeof index4 && index4[k] >= 0) {
            value *= q[k];
            if (value < -2048 || value > 2048)
                return false;
            coeff[index4[k]] = value;
        }
        k++;
    }
    inverse(coeff, out);
    return true;
}

static uint16_t pixel(const jpeg_t *j, int x, int y)
{
    int luma = j->blocks[y / 4 * j->h + x / 4][y % 4 * 4 + x % 4];
    int pos = 4 * (y / j->v) + x / j->h;
    int cb = j->blocks[4][pos] - 128, cr = j->blocks[5][pos] - 128;
    int r = clip(luma + 359 * cr / 256);
    int g = clip(luma - (88 * cb + 183 * cr) / 256);
    int b = clip(luma + 454 * cb / 256);
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}

bool album_jpeg(const uint8_t *data, size_t size, uint16_t *pixels)
{
    if (!data || !pixels || size < 4 || size > 32768 || word(data) != 0xffd8)
        return false;
    jpeg_t j = {.at = data + 2, .end = data + size};
    if (!header(&j))
        return false;
    if (j.components == 1)
        memset(j.blocks, 128, sizeof j.blocks);

    /* Map output pixel centres into the half-resolution image. */
    uint8_t sx[OS_ALBUM_SIZE], sy[OS_ALBUM_SIZE];
    for (int i = 0; i < OS_ALBUM_SIZE; i++) {
        sx[i] = (2 * i + 1) * j.width / (4 * OS_ALBUM_SIZE);
        sy[i] = (2 * i + 1) * j.height / (4 * OS_ALBUM_SIZE);
    }
    int unit = 0, restart = 0, y = 0;
    for (int top = 0; 2 * top < j.height; top += 4 * j.v) {
        int x = 0;
        for (int left = 0; 2 * left < j.width; left += 4 * j.h) {
            if (j.interval && unit && unit % j.interval == 0) {
                if (j.end - j.at < 2 || word(j.at) != 0xffd0 + (restart++ & 7))
                    return false;
                j.at += 2;
                j.left = 0;
                memset(j.predictor, 0, sizeof j.predictor);
            }
            unit++;
            for (int i = 0; i < j.h * j.v; i++)
                if (!block(&j, 0, j.blocks[i]))
                    return false;
            for (int c = 1; c < j.components; c++)
                if (!block(&j, c, j.blocks[3 + c]))
                    return false;
            for (; x < OS_ALBUM_SIZE && sx[x] < left + 4 * j.h; x++)
                for (int row = y; row < OS_ALBUM_SIZE && sy[row] < top + 4 * j.v; row++)
                    pixels[row * OS_ALBUM_SIZE + x] = pixel(&j, sx[x] - left, sy[row] - top);
        }
        while (y < OS_ALBUM_SIZE && sy[y] < top + 4 * j.v)
            y++;
    }
    return j.end - j.at == 2 && word(j.at) == 0xffd9;
}
