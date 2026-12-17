#include <string.h>

#include "common/png.h"
#include "test.h"

/* Reads what png.c writes: one block with the fixed code. Slow and simple. */
typedef struct {
    const uint8_t *p;
    size_t bit;
} reader_t;

static unsigned take(reader_t *r, int n)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++, r->bit++)
        v |= (unsigned)(r->p[r->bit / 8] >> r->bit % 8 & 1) << i;
    return v;
}

static unsigned take_code(reader_t *r, int n)
{
    unsigned v = 0;
    while (n--)
        v = v << 1 | take(r, 1);
    return v;
}

static int take_symbol(reader_t *r)
{
    unsigned v = take_code(r, 7);
    if (v < 24)
        return (int)v + 256;
    v = v << 1 | take(r, 1);
    if (v >= 0x30 && v < 0xc0)
        return (int)v - 0x30;
    if (v >= 0xc0 && v < 0xc8)
        return (int)v - 0xc0 + 280;
    return (int)(v << 1 | take(r, 1)) - 0x190 + 144;
}

static size_t inflate(const uint8_t *in, uint8_t *out, size_t room)
{
    static const int lengths[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                  31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    reader_t r = {in, 0};
    size_t n = 0;
    CHECK_EQ(take(&r, 3), 3);
    for (int s; (s = take_symbol(&r)) != 256;) {
        if (s < 256) {
            if (n < room)
                out[n++] = (uint8_t)s;
            continue;
        }
        int i = s - 257, extra = i < 8 || i == 28 ? 0 : i / 4 - 1;
        int length = lengths[i] + (int)take(&r, extra), d = (int)take_code(&r, 5);
        extra = d < 4 ? 0 : d / 2 - 1;
        int distance = (d < 4 ? d : (2 + d % 2) << extra) + 1 + (int)take(&r, extra);
        CHECK((size_t)distance <= n);
        for (; length && n < room; length--, n++)
            out[n] = out[n - (size_t)distance];
    }
    return n;
}

static void round_trip(int w, int h, int kind)
{
    static uint8_t rgb[240 * 135 * 3], raw[240 * 135 * 3 + 135 + 1];
    for (int i = 0; i < w * h * 3; i++)
        rgb[i] = (uint8_t)(kind == 0 ? 0 : kind == 1 ? rand() : i / 3 % w * 255 / w);
    size_t size, again;
    uint8_t *file = png_encode(rgb, w, h, &size), *second = png_encode(rgb, w, h, &again);
    CHECK(size == again && !memcmp(file, second, size));
    CHECK(!memcmp(file, "\x89PNG\r\n\x1a\n", 8));
    CHECK_EQ(file[16 + 2] << 8 | file[16 + 3], w);
    CHECK_EQ(inflate(file + 33 + 8 + 2, raw, sizeof raw), (w * 3 + 1) * h);
    for (int y = 0; y < h; y++) {
        CHECK_EQ(raw[y * (w * 3 + 1)], 0);
        CHECK(!memcmp(raw + y * (w * 3 + 1) + 1, rgb + y * w * 3, (size_t)w * 3));
    }
    if (kind != 1 && w == 240)
        CHECK(size < 4000);
    free(file);
    free(second);
}

int main(void)
{
    for (int kind = 0; kind < 3; kind++) {
        round_trip(240, 135, kind);
        round_trip(1, 1, kind);
        round_trip(7, 3, kind);
    }
    TEST_END();
}
