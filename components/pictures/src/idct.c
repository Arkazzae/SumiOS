/* Inverse DCT of a block of 8 x 8, and of its low frequencies alone to 4 x 4, 2 x 2 or one pixel. */
#include "jpeg.h"

/* Arithmetic is unsigned, so that values from a damaged file wrap and do nothing worse. */
#define U(x)        ((uint32_t)(x))
#define SHIFT(x, n) ((int32_t)(x) >> (n))

static uint8_t level(int32_t v)
{
    v += 128;
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* Loeffler, Ligtenberg and Moschytz, 11 multiplications, constants in Q13. */
static void eight(uint32_t out[8], const uint32_t in[8])
{
    uint32_t z1 = (in[2] + in[6]) * 4433, a2 = z1 - in[6] * 15137, a3 = z1 + in[2] * 6270;
    uint32_t a0 = (in[0] + in[4]) << 13, a1 = (in[0] - in[4]) << 13;
    uint32_t b0 = a0 + a3, b3 = a0 - a3, b1 = a1 + a2, b2 = a1 - a2;
    uint32_t t0 = in[7], t1 = in[5], t2 = in[3], t3 = in[1];
    uint32_t z5 = (t0 + t2 + t1 + t3) * 9633;
    uint32_t y1 = U(0) - (t0 + t3) * 7373, y2 = U(0) - (t1 + t2) * 20995;
    uint32_t y3 = z5 - (t0 + t2) * 16069, y4 = z5 - (t1 + t3) * 3196;
    t0 = t0 * 2446 + y1 + y3;
    t1 = t1 * 16819 + y2 + y4;
    t2 = t2 * 25172 + y2 + y3;
    t3 = t3 * 12299 + y1 + y4;
    out[0] = b0 + t3;
    out[7] = b0 - t3;
    out[1] = b1 + t2;
    out[6] = b1 - t2;
    out[2] = b2 + t1;
    out[5] = b2 - t1;
    out[3] = b3 + t0;
    out[4] = b3 - t0;
}

static void to_eight(const int16_t *c, uint8_t *out)
{
    uint32_t rows[64], in[8], line[8];
    for (int x = 0; x < 8; x++) {
        const int16_t *p = c + x;
        if (!(p[8] | p[16] | p[24] | p[32] | p[40] | p[48] | p[56])) {
            for (int y = 0; y < 8; y++)
                rows[8 * y + x] = U(p[0]) << 2;
            continue;
        }
        for (int y = 0; y < 8; y++)
            in[y] = U(p[8 * y]);
        eight(line, in);
        for (int y = 0; y < 8; y++)
            rows[8 * y + x] = U(SHIFT(line[y] + (1 << 10), 11));
    }
    for (int y = 0; y < 8; y++, out += 8) {
        eight(line, rows + 8 * y);
        for (int x = 0; x < 8; x++)
            out[x] = level(SHIFT(line[x] + (1 << 17), 18));
    }
}

/* cos(k pi / 8) in Q10, the first one divided by the square root of 2. */
static void four(uint32_t out[4], uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t p = (a + c) * 724, q = (a - c) * 724, r = b * 946 + d * 392, s = b * 392 - d * 946;
    out[0] = p + r;
    out[1] = q + s;
    out[2] = q - s;
    out[3] = p - r;
}

static void to_four(const int16_t *c, uint8_t *out)
{
    uint32_t rows[16], line[4];
    for (int x = 0; x < 4; x++) {
        four(line, U(c[x]), U(c[4 + x]), U(c[8 + x]), U(c[12 + x]));
        for (int y = 0; y < 4; y++)
            rows[4 * y + x] = U(SHIFT(line[y] + (1 << 6), 7));
    }
    for (int y = 0; y < 4; y++, out += 4) {
        const uint32_t *r = rows + 4 * y;
        four(line, r[0], r[1], r[2], r[3]);
        for (int x = 0; x < 4; x++)
            out[x] = level(SHIFT(line[x] + (1 << 14), 15));
    }
}

void picture_idct(int side, const int16_t *c, uint8_t *out)
{
    if (side == 8) {
        to_eight(c, out);
    } else if (side == 4) {
        to_four(c, out);
    } else if (side == 2) {
        int32_t a = c[0] + c[1], b = c[0] - c[1], d = c[2] + c[3], e = c[2] - c[3];
        out[0] = level((a + d + 4) >> 3);
        out[1] = level((b + e + 4) >> 3);
        out[2] = level((a - d + 4) >> 3);
        out[3] = level((b - e + 4) >> 3);
    } else {
        out[0] = level((c[0] + 4) >> 3);
    }
}
