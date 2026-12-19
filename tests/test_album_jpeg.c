#include <string.h>

#include "../components/system/src/album_jpeg.h"
#include "test.h"

/* Synthetic 31x29 JPEG with red, green, blue and white rectangles split at
 * x=16 and y=16. Pillow quality 90, optimized 4:2:0, restart every two MCUs. */
static const uint8_t sample[] = {
    255, 216, 255, 224, 0, 16, 74, 70, 73, 70, 0, 1, 1, 0, 0, 1,
    0, 1, 0, 0, 255, 219, 0, 67, 0, 3, 2, 2, 3, 2, 2, 3,
    3, 3, 3, 4, 3, 3, 4, 5, 8, 5, 5, 4, 4, 5, 10, 7,
    7, 6, 8, 12, 10, 12, 12, 11, 10, 11, 11, 13, 14, 18, 16, 13,
    14, 17, 14, 11, 11, 16, 22, 16, 17, 19, 20, 21, 21, 21, 12, 15,
    23, 24, 22, 20, 24, 18, 20, 21, 20, 255, 219, 0, 67, 1, 3, 4,
    4, 5, 4, 5, 9, 5, 5, 9, 20, 13, 11, 13, 20, 20, 20, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 255, 192,
    0, 17, 8, 0, 29, 0, 31, 3, 1, 34, 0, 2, 17, 1, 3, 17,
    1, 255, 196, 0, 23, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 8, 9, 10, 255, 196, 0, 20, 16, 1,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    255, 196, 0, 23, 1, 0, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 6, 7, 9, 10, 255, 196, 0, 20, 17, 1, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 255,
    221, 0, 4, 0, 2, 255, 218, 0, 12, 3, 1, 0, 2, 17, 3, 17,
    0, 63, 0, 157, 0, 35, 21, 77, 99, 0, 73, 51, 30, 255, 208, 207,
    112, 21, 76, 14, 233, 108, 4, 172, 28, 63, 255, 217,
};

int main(void)
{
    enum { side = OS_ALBUM_SIZE };
    uint16_t pixels[side * side] = {0};
    CHECK(album_jpeg(sample, sizeof sample, pixels));
    const uint16_t colours[] = {0xf800, 0x07e0, 0x001f, 0xffff};
    for (int y = 0; y < side; y++)
        for (int x = 0; x < side; x++) {
            int right = (2 * x + 1) * 31 >= 32 * side;
            int bottom = (2 * y + 1) * 29 >= 32 * side;
            CHECK_EQ(pixels[y * side + x], colours[2 * bottom + right]);
        }

    /* A grey block with DC=0 and just the first horizontal AC term (+511).
     * The entropy bits are DC 0, AC 0 111111111, EOB 10, padding 111. */
    uint8_t grey[] = {
        255, 216, 255, 219, 0, 67, 0,
        [71] = 255, 192, 0, 11, 8, 0, 8, 0, 8, 1, 1, 17, 0,
        255, 196, 0, 39,
        0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        16, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9, 0,
        255, 218, 0, 8, 1, 1, 0, 0, 63, 0, 0x3f, 0xf7, 255, 217,
    };
    memset(grey + 7, 1, 64);
    CHECK(album_jpeg(grey, sizeof grey, pixels));
    CHECK_EQ(pixels[0] >> 11, 26);
    CHECK_EQ(pixels[side - 1] >> 11, 5);
    CHECK_EQ(pixels[0], pixels[side * (side - 1)]);

    CHECK(!album_jpeg(NULL, sizeof sample, pixels));
    CHECK(!album_jpeg(sample, sizeof sample, NULL));
    CHECK(!album_jpeg(sample, 32769, pixels));
    for (size_t i = 0; i < sizeof sample; i++)
        CHECK(!album_jpeg(sample, i, pixels));

    static const struct {
        int position;
        uint8_t value;
    } invalid[] = {
        {4, 255},    /* APP0 beyond the end. */
        {24, 4},     /* Quantization table out of range. */
        {159, 194},  /* Progressive frame. */
        {163, 3},    /* Height over 512. */
        {169, 49},   /* Unsupported sampling factors. */
        {182, 3},    /* Too many one-bit codes. */
        {283, 2},    /* Unknown AC table. */
        {302, 209},  /* Wrong restart number. */
        {315, 0},    /* Missing EOI. */
    };
    for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
        uint8_t bad[sizeof sample];
        memcpy(bad, sample, sizeof bad);
        bad[invalid[i].position] = invalid[i].value;
        CHECK(!album_jpeg(bad, sizeof bad, pixels));
    }
    TEST_END();
}
