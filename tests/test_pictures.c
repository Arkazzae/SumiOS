/* The picture decoders on the files of tests/pictures: every pixel, other views, files that end
 * early, a card that fails, and files with mistakes in them. More of those with
 *
 *     build/host/test_pictures <how many of each file> <seed> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pictures/pictures.h"
#include "test.h"

enum { WIDTH = 120, HEIGHT = 80, MEMORY = 45000, PIXELS = PICTURE_W * PICTURE_H, FILE_MAX_SIZE = 40000 };

static const struct {
    const char *name;
    picture_format_t format;
    int most; /* A pixel may be this far off, for the files that lose something. */
} files[] = {
    {"baseline.jpg", PICTURE_JPEG, 180}, {"progressive.jpg", PICTURE_JPEG, 40}, {"turned.jpg", PICTURE_JPEG, 40},
    {"colour.png", PICTURE_PNG, 0},     {"interlaced.png", PICTURE_PNG, 0},    {"palette.png", PICTURE_PNG, 16},
    {"interlaced.gif", PICTURE_GIF, 16}, {"rows.gif", PICTURE_GIF, 16},          {"colour.bmp", PICTURE_BMP, 0},
};
enum { FILES = sizeof files / sizeof files[0] };

typedef struct {
    const uint8_t *data;
    uint32_t size, fails_at; /* A read behind it gives nothing. */
    uint32_t read;
} card_t;

static size_t read_card(void *user, uint32_t at, void *data, size_t size)
{
    card_t *c = user;
    CHECK(at <= c->size && size <= c->size - at);
    if (at + size > c->fails_at)
        return 0;
    memcpy(data, c->data + at, size);
    c->read += (uint32_t)size;
    return size;
}

static uint32_t load(const char *name, uint8_t data[FILE_MAX_SIZE])
{
    char path[128];
    snprintf(path, sizeof path, "tests/pictures/%s", name);
    FILE *f = fopen(path, "rb");
    CHECK(f);
    size_t size = f ? fread(data, 1, FILE_MAX_SIZE, f) : 0;
    CHECK(size && size < FILE_MAX_SIZE);
    if (f)
        fclose(f);
    return (uint32_t)size;
}

static void drawn(int x, int y, int out[3])
{
    bool sun = (x - 34) * (x - 34) + (y - 30) * (y - 30) < 400;
    bool box = x >= 70 && x < 110 && y >= 44 && y < 70;
    out[0] = sun ? 240 : box ? 24 : x * 2;
    out[1] = sun ? 200 : box ? 40 : y * 3;
    out[2] = sun ? 40 : box ? 160 : 120;
}

static int off(int a, int b, int cut)
{
    b &= ~cut;
    return a < b ? b - a : a - b;
}

/* Draws a view to its end, in steps of `work`, which must not read more than they are given. */
static picture_result_t show(picture_t *p, card_t *card, const picture_view_t *v, uint16_t *pixels, int work)
{
    picture_result_t r;
    long steps = 0;
    picture_view(p, v);
    do {
        card->read = 0;
        r = picture_step(p, pixels, work);
        CHECK(card->read <= (uint32_t)work + 6000);
        CHECK(++steps < 200000);
    } while (r == PICTURE_MORE && steps < 200000);
    return r;
}

static const picture_view_t whole = {WIDTH, HEIGHT, 0, 0, 60, 27, WIDTH, HEIGHT, true};

static void pixels_of_every_file(void)
{
    static uint8_t data[FILE_MAX_SIZE];
    static uint16_t pixels[PIXELS];
    for (int i = 0; i < FILES; i++) {
        card_t card = {data, load(files[i].name, data), UINT32_MAX, 0};
        picture_source_t source = {read_card, &card, card.size};
        picture_t *p = malloc(MEMORY);
        uint32_t w, h;
        long sum = 0;
        int most = 0;
        CHECK_EQ(picture_open(p, MEMORY, &source), PICTURE_MORE);
        CHECK_EQ(picture_format(p), files[i].format);
        picture_size(p, &w, &h);
        CHECK_EQ(w, WIDTH);
        CHECK_EQ(h, HEIGHT);
        memset(pixels, 0xAA, sizeof pixels);
        CHECK_EQ(show(p, &card, &whole, pixels, 1000), PICTURE_DONE);
        CHECK(picture_painted(p));
        for (int y = 0; y < PICTURE_H; y++)
            for (int x = 0; x < PICTURE_W; x++) {
                uint16_t v = pixels[y * PICTURE_W + x];
                int want[3], sx = x - whole.x, sy = y - whole.y;
                if (sx < 0 || sy < 0 || sx >= WIDTH || sy >= HEIGHT) {
                    CHECK_EQ(v, 0);
                    continue;
                }
                drawn(sx, sy, want);
                int d[3] = {off(v >> 11 << 3, want[0], 7), off((v >> 5 & 63) << 2, want[1], 3),
                            off((v & 31) << 3, want[2], 7)};
                for (int c = 0; c < 3; c++) {
                    sum += d[c];
                    most = d[c] > most ? d[c] : most;
                }
            }
        if (most > files[i].most || sum > 3L * WIDTH * HEIGHT * 3)
            printf("%s: %d at most, %.2f on average\n", files[i].name, most, (double)sum / (3 * WIDTH * HEIGHT));
        CHECK(most <= files[i].most);
        CHECK(sum <= 3L * WIDTH * HEIGHT * 3);
        free(p);
    }
}

/* A part of the picture is the same after any other views, and in steps of any size. */
static void views(void)
{
    static const picture_view_t others[] = {
        {960, 640, 700, 500, 0, 0, 240, 135, false},  {960, 640, 0, 300, 0, 0, 240, 135, false},
        {240, 160, 0, 25, 0, 0, 240, 135, true},      {60, 40, 0, 0, 90, 47, 60, 40, true},
        {960, 640, 301, 77, 0, 0, 240, 135, false},   {7, 5, 0, 0, 0, 0, 7, 5, true},
        {1, 1, 0, 0, 239, 134, 1, 1, true},
    };
    static uint8_t data[FILE_MAX_SIZE];
    static uint16_t fresh[PIXELS], pixels[PIXELS];
    for (int i = 0; i < FILES; i++) {
        card_t card = {data, load(files[i].name, data), UINT32_MAX, 0};
        picture_source_t source = {read_card, &card, card.size};
        picture_t *p = malloc(MEMORY), *q = malloc(MEMORY);
        CHECK_EQ(picture_open(p, MEMORY, &source), PICTURE_MORE);
        for (size_t k = 0; k < sizeof others / sizeof others[0]; k++) {
            memset(fresh, 0x55, sizeof fresh);
            memset(pixels, 0x55, sizeof pixels);
            CHECK_EQ(picture_open(q, MEMORY, &source), PICTURE_MORE);
            CHECK_EQ(show(q, &card, &others[k], fresh, 100000), PICTURE_DONE);
            picture_view(p, &whole); /* One that is given up. */
            picture_step(p, pixels, 1);
            memset(pixels, 0x55, sizeof pixels);
            CHECK_EQ(show(p, &card, &others[k], pixels, 1 + (int)k * 77), PICTURE_DONE);
            CHECK(!memcmp(fresh, pixels, sizeof pixels));
        }
        free(p);
        free(q);
    }
}

/* Every file cut short, and a card that stops answering. */
static void ends_early(void)
{
    static uint8_t data[FILE_MAX_SIZE];
    static uint16_t pixels[PIXELS];
    for (int i = 0; i < FILES; i++) {
        uint32_t size = load(files[i].name, data);
        for (uint32_t cut = 0; cut < size; cut += cut < 1000 ? 1 : 97) {
            uint8_t *copy = malloc(cut + 1);
            memcpy(copy, data, cut);
            card_t card = {copy, cut, UINT32_MAX, 0};
            picture_source_t source = {read_card, &card, cut};
            picture_t *p = malloc(MEMORY);
            picture_result_t r = picture_open(p, MEMORY, &source);
            if (r == PICTURE_MORE)
                r = show(p, &card, &whole, pixels, 5000);
            /* Only the last few bytes can be missed without a loss. */
            CHECK(r == PICTURE_DAMAGED || (r == PICTURE_DONE && cut + 64 > size));
            free(p);

            card = (card_t){data, size, cut, 0};
            source = (picture_source_t){read_card, &card, size};
            p = malloc(MEMORY);
            r = picture_open(p, MEMORY, &source);
            if (r == PICTURE_MORE)
                r = show(p, &card, &whole, pixels, 5000);
            CHECK(r == PICTURE_LOST || (r == PICTURE_DONE && cut + 600 > size));
            free(p);
            free(copy);
        }
    }
}

static uint32_t seed = 1;

static uint32_t rnd(uint32_t n)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % n;
}

/* Nothing but the block and the screen is touched, whatever the file says, and every view ends. */
static void mistakes(int times)
{
    static uint8_t data[FILE_MAX_SIZE], copy[FILE_MAX_SIZE];
    uint16_t *pixels = malloc(PIXELS * sizeof *pixels);
    unsigned results[6] = {0};
    for (int i = 0; i < FILES; i++) {
        uint32_t size = load(files[i].name, data);
        for (int n = 0; n < times; n++) {
            memcpy(copy, data, size);
            uint32_t early = size < 700 ? size : 700;
            for (uint32_t k = 1 + rnd(4); k; k--) {
                uint32_t at = rnd(3) ? rnd(early) : rnd(size);
                copy[at] = rnd(2) ? (uint8_t)rnd(256) : copy[at] ^ (uint8_t)(1u << rnd(8));
            }
            card_t card = {copy, size, UINT32_MAX, 0};
            picture_source_t source = {read_card, &card, size};
            size_t memory = rnd(4) ? MEMORY : PICTURE_LEAST + rnd(MEMORY - PICTURE_LEAST);
            picture_t *p = malloc(memory);
            picture_result_t r = picture_open(p, memory, &source);
            for (int k = 0; k < 2 && r == PICTURE_MORE; k++) {
                uint32_t w, h;
                picture_size(p, &w, &h);
                uint32_t most_w = k ? 8 * w : w < PICTURE_W ? w : PICTURE_W;
                uint32_t most_h = k ? 8 * h : h < PICTURE_H ? h : PICTURE_H;
                picture_view_t v = {1 + (int32_t)rnd(most_w), 1 + (int32_t)rnd(most_h), 0, 0, 0, 0, 0, 0, rnd(2)};
                v.w = (int16_t)(v.width < PICTURE_W ? v.width : PICTURE_W);
                v.h = (int16_t)(v.height < PICTURE_H ? v.height : PICTURE_H);
                v.left = (int32_t)rnd((uint32_t)(v.width - v.w + 1));
                v.top = (int32_t)rnd((uint32_t)(v.height - v.h + 1));
                v.x = (int16_t)rnd((uint32_t)(PICTURE_W - v.w + 1));
                v.y = (int16_t)rnd((uint32_t)(PICTURE_H - v.h + 1));
                CHECK(w && h);
                picture_result_t end = show(p, &card, &v, pixels, 20000);
                results[end]++;
            }
            results[r] += r != PICTURE_MORE;
            free(p);
        }
    }
    CHECK(results[PICTURE_DONE] && results[PICTURE_DAMAGED] && results[PICTURE_LARGE] && !results[PICTURE_MORE]);
    printf("pictures: files with mistakes: %u shown, %u damaged, %u too large, %u foreign\n", results[PICTURE_DONE],
           results[PICTURE_DAMAGED], results[PICTURE_LARGE], results[PICTURE_FOREIGN]);
    free(pixels);
}

static void refused(void)
{
    static const struct {
        const char *head;
        picture_format_t format;
    } others[] = {{"RIFF\1\1\1\1WEBPVP8 ", PICTURE_WEBP},
                  {"\1\1\1\x18" "ftypheic\1\1\1\1", PICTURE_HEIC},
                  {"just some text here", PICTURE_UNKNOWN}};
    static uint64_t memory[PICTURE_LEAST / 8];
    for (int i = 0; i < 3; i++) {
        card_t card = {(const uint8_t *)others[i].head, 16, UINT32_MAX, 0};
        picture_source_t source = {read_card, &card, 16};
        CHECK_EQ(picture_open(memory, sizeof memory, &source),
                 others[i].format ? PICTURE_FOREIGN : PICTURE_DAMAGED);
        CHECK_EQ(picture_format((picture_t *)memory), others[i].format);
    }
}

int main(int argc, char **argv)
{
    if (argc > 2)
        seed = (uint32_t)atoi(argv[2]) | 1;
    if (argc > 1) {
        mistakes(atoi(argv[1]));
        TEST_END();
    }
    pixels_of_every_file();
    views();
    ends_early();
    refused();
    mistakes(400);
    TEST_END();
}
