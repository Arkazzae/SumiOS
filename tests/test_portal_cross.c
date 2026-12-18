/* The device's encoder against the browser's decoder. Pictures of several kinds are encoded group by
 * group with portal_screen_group, as the screen's hook does, and written with the pictures
 * themselves to build/host/portal-cross.bin. tools/portal/test_cross.mjs decodes them with
 * components/portal/web/codec.js and compares, as `make test-portal` runs it. */
#include <stdio.h>
#include <string.h>

#include "portal/screen.h"
#include "test.h"

enum { W = PORTAL_SCREEN_W, H = PORTAL_SCREEN_ROWS, STRIDE = PORTAL_SCREEN_STRIDE };

static uint16_t picture[W * H];            /* Row after row, as the browser keeps it. */
static uint16_t columns[W * STRIDE];       /* Column after column, as the panel gets them. */
static uint8_t message[PORTAL_SCREEN_MAX]; /* One at a time. */
static uint32_t seed = 1;

static uint32_t next(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
}

static void put32(FILE *f, uint32_t v)
{
    uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    fwrite(b, 1, 4, f);
}

/* Kinds of pictures: flat, stripes, noise, runs of every length near the limits, and gradients. */
static uint16_t pixel(int kind, int x, int y)
{
    switch (kind) {
    case 0:
        return 0;
    case 1:
        return y / 9 % 2 ? 0xffff : 0x1234;
    case 2:
        return (uint16_t)next();
    case 3:
        return (uint16_t)((x * H + y) / (1 + (x % 140)) % 3 * 0x5555);
    case 4:
        return (uint16_t)(x << 8 | y);
    default:
        return next() % 4 ? 0x0841 : (uint16_t)next();
    }
}

int main(void)
{
    FILE *f = fopen("build/host/portal-cross.bin", "wb");
    CHECK(f != NULL);
    if (!f)
        return 1;
    /* Groups the screen sends: the whole width in 16s, and ranges that start anywhere. */
    static const int groups[][2] = {{0, 16},  {16, 16},  {32, 16},  {48, 16},  {64, 16},
                                    {80, 16}, {96, 16},  {112, 16}, {128, 16}, {144, 16},
                                    {160, 16}, {176, 16}, {192, 16}, {208, 16}, {224, 16},
                                    {3, 5},   {101, 1},  {230, 10}, {120, 13}};
    int kinds = 6, count = (int)(sizeof groups / sizeof *groups);
    put32(f, (uint32_t)kinds);
    for (int kind = 0; kind < kinds; kind++) {
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                picture[y * W + x] = pixel(kind, x, y);
        for (int x = 0; x < W; x++) {
            for (int y = 0; y < H; y++)
                columns[x * STRIDE + y] = picture[y * W + x];
            columns[x * STRIDE + H] = 0xdead; /* Outside the glass: never sent. */
        }
        put32(f, (uint32_t)count);
        for (int g = 0; g < count; g++) {
            int x = groups[g][0], n = groups[g][1];
            size_t size = portal_screen_group(message, x, n, columns + x * STRIDE);
            CHECK(size > PORTAL_SCREEN_HEAD && size <= PORTAL_SCREEN_SIZE(n));
            put32(f, (uint32_t)size);
            fwrite(message, 1, size, f);
        }
        for (int i = 0; i < W * H; i++) {
            uint8_t b[2] = {(uint8_t)picture[i], (uint8_t)(picture[i] >> 8)};
            fwrite(b, 1, 2, f);
        }
    }
    CHECK(fclose(f) == 0);
    TEST_END();
}
