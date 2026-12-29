/* The picture decoders on the files of tests/pictures: every pixel, other views, files that end
 * early, a card that fails, files made to be slow, and files with mistakes in them. More of those with
 *
 *     build/host/test_pictures <how many of each file> <seed> */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "pictures/pictures.h"
#include "pictures_made.h"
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
    int fails_in;  /* The read that gives nothing, counted down, 0 for none. */
    uint32_t cost; /* Microseconds on the card of the device, docs/hardware.md. What it takes to find a
                    * place in a long file is in targets/s3/tests/test_pictures.c. */
    uint32_t held; /* Behind the last sector that was read, which costs nothing again. */
} card_t;

static size_t read_card(void *user, uint32_t at, void *data, size_t size)
{
    card_t *c = user;
    CHECK(at <= c->size && size <= c->size - at);
    if (at + size > c->fails_at || (c->fails_in && !--c->fails_in))
        return 0;
    if (size) {
        uint32_t first = at / 512, end = (at + (uint32_t)size - 1) / 512 + 1;
        c->cost += 10 + 700 * (end - first - (first + 1 == c->held));
        c->held = end;
    }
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
        card_t card = {data, load(files[i].name, data), UINT32_MAX, 0, 0, 0, 0};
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
        card_t card = {data, load(files[i].name, data), UINT32_MAX, 0, 0, 0, 0};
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
            card_t card = {copy, cut, UINT32_MAX, 0, 0, 0, 0};
            picture_source_t source = {read_card, &card, cut};
            picture_t *p = malloc(MEMORY);
            picture_result_t r = picture_open(p, MEMORY, &source);
            if (r == PICTURE_MORE)
                r = show(p, &card, &whole, pixels, 5000);
            /* Only the last few bytes can be missed without a loss. */
            CHECK(r == PICTURE_DAMAGED || (r == PICTURE_DONE && cut + 64 > size));
            free(p);

            card = (card_t){data, size, cut, 0, 0, 0, 0};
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

/* --- Files that are made here --- */

enum { SAMPLE_W = 37, SAMPLE_H = 29 };
enum { SAMPLE_PNG = 30, SAMPLE_BMP = 9, SAMPLE_JPEG = 4, SAMPLES = SAMPLE_PNG + SAMPLE_BMP + SAMPLE_JPEG };

/* The kinds that tests/pictures does not have. */
static uint32_t sample(int i, uint8_t data[FILE_MAX_SIZE])
{
    static const uint8_t png[SAMPLE_PNG / 2][2] = {{1, 0}, {2, 0}, {4, 0}, {8, 0}, {16, 0}, {8, 2}, {16, 2}, {1, 3},
                                                   {2, 3}, {4, 3}, {8, 3}, {8, 4}, {16, 4}, {8, 6}, {16, 6}};
    static const uint32_t masks[2][3] = {{0xF800, 0x7E0, 0x1F}, {0x3FF00000, 0xFFC00, 0x3FF}};
    static const uint8_t bmp[SAMPLE_BMP] = {1, 4, 8, 16, 24, 32, 24, 16, 32};
    static const jpeg_make_t jpeg[SAMPLE_JPEG] = {{SAMPLE_W, SAMPLE_H, 1, 1, 1, 3, NULL},
                                                  {SAMPLE_W, SAMPLE_H, 3, 2, 2, 2, NULL},
                                                  {SAMPLE_W, SAMPLE_H, 3, 2, 1, 1, NULL},
                                                  {SAMPLE_W, SAMPLE_H, 3, 1, 1, 0, NULL}};
    made_t m = {0};
    if (i < SAMPLE_PNG) {
        unsigned depth = png[i / 2][0], type = png[i / 2][1];
        make_png(&m, SAMPLE_W, SAMPLE_H, depth, type, i & 1, type < 4, false);
    } else if ((i -= SAMPLE_PNG) < SAMPLE_BMP) {
        make_bmp(&m, SAMPLE_W, SAMPLE_H, bmp[i], i & 1, i < 7 ? NULL : masks[i - 7]);
    } else {
        make_jpeg(&m, jpeg[i - SAMPLE_BMP]);
    }
    CHECK(m.size < FILE_MAX_SIZE);
    memcpy(data, m.data, m.size);
    free(m.data);
    return m.size;
}

/* They all open, and look the same in steps of any size. */
static void samples(void)
{
    static uint8_t data[FILE_MAX_SIZE];
    static uint16_t fresh[PIXELS], pixels[PIXELS];
    static const picture_view_t close = {8 * SAMPLE_W, 8 * SAMPLE_H, 30, 60, 0, 0, 240, 135, true};
    for (int i = 0; i < SAMPLES; i++) {
        card_t card = {data, sample(i, data), UINT32_MAX, 0, 0, 0, 0};
        picture_source_t source = {read_card, &card, card.size};
        picture_t *p = malloc(MEMORY);
        uint32_t w, h;
        CHECK_EQ(picture_open(p, MEMORY, &source), PICTURE_MORE);
        picture_size(p, &w, &h);
        CHECK(w == SAMPLE_W && h == SAMPLE_H);
        CHECK_EQ(show(p, &card, &close, fresh, 100000), PICTURE_DONE);
        CHECK_EQ(show(p, &card, &close, pixels, 1), PICTURE_DONE);
        CHECK(!memcmp(fresh, pixels, sizeof pixels));
        free(p);
    }
}

/* One read fails wherever it may, and the card answers again. The next views are as if nothing had
 * happened, and one that fails as well does no harm. */
static void one_read_fails(const char *name, const uint8_t *data, uint32_t size)
{
    static uint16_t good[3][PIXELS], pixels[PIXELS];
    card_t card = {data, size, UINT32_MAX, 0, 0, 0, 0};
    picture_source_t source = {read_card, &card, size};
    picture_t *p = malloc(MEMORY);
    picture_view_t views[3] = {{0}};
    uint32_t w, h;
    int bad = 0, n = 1;
    CHECK_EQ(picture_open(p, MEMORY, &source), PICTURE_MORE);
    picture_size(p, &w, &h);
    int32_t fit = (int32_t)(w * PICTURE_H > h * PICTURE_W ? w / PICTURE_W : h / PICTURE_H) + 1;
    for (int k = 0; k < 3; k++) {
        picture_view_t *v = &views[k];
        v->width = (int32_t)w / (k == 1 ? 1 : fit);
        v->height = (int32_t)h / (k == 1 ? 1 : fit);
        v->w = (int16_t)(v->width < PICTURE_W ? v->width : PICTURE_W);
        v->h = (int16_t)(v->height < PICTURE_H ? v->height : PICTURE_H);
        v->left = (v->width - v->w) / 2;
        v->top = (v->height - v->h) / 2;
        v->clear = true;
        CHECK_EQ(picture_open(p, MEMORY, &source), PICTURE_MORE);
        CHECK_EQ(show(p, &card, v, good[k], 100000), PICTURE_DONE);
    }
    for (;; n++) {
        CHECK_EQ(picture_open(p, MEMORY, &source), PICTURE_MORE);
        card.fails_in = n;
        if (show(p, &card, &views[0], pixels, 2000) != PICTURE_LOST)
            break;
        if (n % 2) { /* Twice in a row. */
            card.fails_in = 1;
            CHECK_EQ(show(p, &card, &views[1], pixels, 2000), PICTURE_LOST);
        }
        for (int k = 1; k < 4; k++) {
            picture_result_t r = show(p, &card, &views[k % 3], pixels, 100000);
            bad += r != PICTURE_DONE || memcmp(pixels, good[k % 3], sizeof pixels);
        }
    }
    if (bad)
        printf("%s: %d views are wrong after a failed read\n", name, bad);
    CHECK_EQ(bad, 0);
    CHECK(n > 1);
    free(p);
}

static void reads_fail(void)
{
    static uint8_t data[FILE_MAX_SIZE];
    for (int i = 0; i < FILES; i++) {
        uint32_t size = load(files[i].name, data);
        one_read_fails(files[i].name, data, size);
    }
    made_t thumb = {0}, m = {0}, scans = {0};
    make_jpeg(&thumb, (jpeg_make_t){160, 120, 3, 2, 2, 0, NULL});
    make_jpeg(&m, (jpeg_make_t){1600, 1200, 1, 1, 1, 0, &thumb});
    one_read_fails("thumbnail", m.data, m.size);
    make_scans(&scans, 400, 300, 12, false);
    one_read_fails("scans", scans.data, scans.size);
    free(thumb.data);
    free(m.data);
    free(scans.data);
}

static double cpu_ms(void)
{
    return (double)clock() * 1e3 / CLOCKS_PER_SEC;
}

enum { STEP = 8000, OPEN_MOST = 1010000, STEP_MOST = STEP + 12000, STEP_CPU = 60, APP_MEMORY = 46408 };

/* Opens a file and draws it small and large. No call may take more of the card, or of the processor
 * here, than is good on the device. Gives the result of the small one. */
static picture_result_t in_time(const char *name, made_t *m, int calls_most)
{
    uint8_t *data = malloc(m->size); /* Exactly as much. */
    memcpy(data, m->data, m->size);
    static uint16_t pixels[PIXELS];
    card_t card = {data, m->size, UINT32_MAX, 0, 0, 0, 0};
    picture_source_t source = {read_card, &card, m->size};
    picture_t *p = malloc(APP_MEMORY);
    double cpu = cpu_ms(), most_cpu = 0;
    picture_result_t r = picture_open(p, APP_MEMORY, &source), small = r;
    uint32_t opened = card.cost, w = 0, h = 0, most = 0;
    cpu = cpu_ms() - cpu;
    CHECK(opened <= OPEN_MOST && cpu < 1000);
    if (r == PICTURE_MORE)
        picture_size(p, &w, &h);
    for (int k = 0; k < 3 && w; k++) {
        /* Fitted, one to one, and as large as it can be. */
        picture_view_t v = {(int32_t)w * (k == 2 ? 8 : 1), (int32_t)h * (k == 2 ? 8 : 1), 0, 0, 0, 0, 0, 0, true};
        if (!k) {
            v.width = v.width < PICTURE_W ? v.width : PICTURE_W;
            v.height = v.height < PICTURE_H ? v.height : PICTURE_H;
        }
        v.w = (int16_t)(v.width < PICTURE_W ? v.width : PICTURE_W);
        v.h = (int16_t)(v.height < PICTURE_H ? v.height : PICTURE_H);
        card.cost = 0;
        double from = cpu_ms();
        picture_view(p, &v);
        for (int i = 0; i < calls_most; i++) {
            most = card.cost > most ? card.cost : most;
            most_cpu = cpu_ms() - from > most_cpu ? cpu_ms() - from : most_cpu;
            card.cost = 0;
            from = cpu_ms();
            if ((r = picture_step(p, pixels, STEP)) != PICTURE_MORE)
                break;
        }
        most = card.cost > most ? card.cost : most;
        most_cpu = cpu_ms() - from > most_cpu ? cpu_ms() - from : most_cpu;
        small = k ? small : r;
    }
    if (most > STEP_MOST || most_cpu > STEP_CPU || opened > OPEN_MOST)
        printf("%s: opened in %u us of the card, a step takes up to %u us and %.1f ms of this processor\n", name,
               opened, most, most_cpu);
    CHECK(most <= STEP_MOST && most_cpu <= STEP_CPU);
    free(p);
    free(data);
    free(m->data);
    *m = (made_t){0};
    return small;
}

/* The processor time of a file with 65,535 short rows. */
static double tall_ms(bool interlaced)
{
    static uint16_t pixels[PIXELS];
    static const picture_view_t v = {8, PICTURE_H, 0, 0, 0, 0, 8, PICTURE_H, true};
    double least = 1e9;
    made_t m = {0};
    make_png(&m, 8, 65535, 1, 0, interlaced, false, true);
    for (int i = 0; i < 5; i++) {
        card_t card = {m.data, m.size, UINT32_MAX, 0, 0, 0, 0};
        picture_source_t source = {read_card, &card, m.size};
        picture_t *p = malloc(MEMORY);
        CHECK_EQ(picture_open(p, MEMORY, &source), PICTURE_MORE);
        double from = cpu_ms();
        CHECK_EQ(show(p, &card, &v, pixels, STEP), PICTURE_DONE);
        from = cpu_ms() - from;
        least = from < least ? from : least;
        free(p);
    }
    free(m.data);
    return least;
}

/* Files that are small or not, but would keep a decoder busy without a pixel. */
static void made_to_be_slow(void)
{
    enum { LONG = 3 << 20, CALLS = 3000 };
    static uint8_t big[65535];
    made_t m = {0}, k = {0};
    jpeg_make_t grey = {160, 120, 1, 1, 1, 0, NULL};

    /* Fill bytes where a marker or data should be, and data without a marker. */
    make_scans(&m, 160, 120, 0, false);
    m.size -= 2;
    put_bytes(&m, 255, LONG);
    CHECK_EQ(in_time("fill bytes after a scan", &m, CALLS), PICTURE_DAMAGED);
    make_scans(&m, 160, 120, 0, false);
    m.size -= 2;
    for (int i = 0; i < LONG / 2; i++)
        put_big(&m, 0xFF00, 2);
    CHECK_EQ(in_time("a scan of FF 00", &m, CALLS), PICTURE_DAMAGED);
    make_scans(&m, 160, 120, 0, false);
    m.size -= 2;
    put_byte(&m, 0);
    for (int i = 0; i < LONG / 2; i++)
        put_big(&m, 0xFF00, 2);
    CHECK_EQ(in_time("a scan of FF 00, odd", &m, CALLS), PICTURE_DAMAGED);
    make_jpeg(&m, grey);
    m.size -= 40;
    put_bytes(&m, 255, LONG);
    CHECK_EQ(in_time("fill bytes in a scan", &m, CALLS), PICTURE_DAMAGED);

    /* Tables again and again, in front of the first scan and behind it. */
    for (int late = 0; late < 2; late++)
        for (int kind = 0; kind < 2; kind++) {
            make_scans(&m, 160, 120, 0, false);
            uint32_t tail = m.size;
            if (kind)
                put_codes(&k, 0x13, 1, "\0", 1);
            else
                put_byte(&k, 0), put_bytes(&k, 1, 64);
            const uint8_t *table = k.data + (kind ? 4 : 0);
            uint32_t size = kind ? 18 : 65, n = 0;
            for (; n + size <= 65533; n += size)
                memcpy(big + n, table, size);
            m.size = late ? tail - 2 : 2;
            for (int i = 0; i < 128; i++) {
                put_marker(&m, kind ? 0xC4 : 0xDB, n);
                put(&m, big, n);
            }
            if (!late) {
                made_t rest = {0};
                make_scans(&rest, 160, 120, 0, false);
                put(&m, rest.data + 2, rest.size - 2);
                free(rest.data);
            }
            CHECK_EQ(in_time(late ? "late tables" : "tables", &m, CALLS), PICTURE_DAMAGED);
            free(k.data);
            k = (made_t){0};
        }
    /* The same in segments that are as short as they should be. */
    make_scans(&m, 160, 120, 0, false);
    m.size -= 2;
    for (int i = 0; i < 1900; i++) {
        put_marker(&m, 0xDB, 8 * 65);
        for (int t = 0; t < 8; t++) {
            put_byte(&m, 0);
            put_bytes(&m, 1, 64);
        }
    }
    put_big(&m, 0xFFD9, 2);
    CHECK_EQ(in_time("many short tables", &m, CALLS), PICTURE_DONE);

    /* Exif with as many entries as fit, twice. */
    put_big(&k, 0xFFD8, 2);
    put_marker(&k, 0xE1, 65000);
    put(&k, "Exif\0\0II*\0\10\0\0\0\30\25", 16);
    put_bytes(&k, 0, 65000 - 16);
    made_t rest = {0};
    make_jpeg(&rest, grey);
    put(&k, rest.data + 2, rest.size - 2);
    free(rest.data);
    CHECK_EQ(in_time("entries of Exif", &k, CALLS), PICTURE_DONE);

    /* Blocks of deflate without anything in them. */
    for (int kind = 0; kind < 2; kind++) {
        put_png(&m, 100, 100, 8, 2, false);
        put(&k, "x\1", 2);
        /* The first kind makes its tables for each block, so there are fewer. */
        for (int i = 0; i < (kind ? LONG : LONG / 32) / 5; i++)
            put(&k, kind ? "\0\0\0\377\377" : "\2\10 \200\0", 5);
        put_chunk(&m, "IDAT", k.data, k.size);
        free(k.data);
        k = (made_t){0};
        CHECK_EQ(in_time(kind ? "empty stored blocks" : "empty blocks", &m, 200000), PICTURE_DAMAGED);
    }

    /* Data in thousands of chunks, nearly all empty. */
    for (int first = 0; first < 2; first++) {
        put_png(&m, 100, 100, 8, 2, false);
        if (first)
            put_chunk(&m, "IDAT", "x\1\0", 3);
        for (int i = 0; i < LONG / 12; i++)
            put_chunk(&m, "IDAT", "", 0);
        CHECK_EQ(in_time("empty chunks", &m, CALLS), PICTURE_DAMAGED);
    }
    put_png(&m, 100, 100, 8, 3, false);
    for (int i = 0; i < 249; i++) {
        put_chunk(&m, "PLTE", big, 768);
        put_chunk(&m, "tRNS", big, 256);
    }
    put_chunk(&m, "IDAT", "x\1", 2);
    CHECK_EQ(in_time("palettes", &m, CALLS), PICTURE_DAMAGED);

    /* Extensions, short and long. */
    for (int size = 1; size < 256; size += 254) {
        put(&m, "GIF89a\11\0\11\0\200\0\0\0\0\0\0\0\0", 19);
        for (int i = 0; i < 19990; i++) {
            put(&m, "!\376", 2);
            put_byte(&m, (unsigned)size);
            put_bytes(&m, 1, (uint32_t)size);
            put_byte(&m, 0);
        }
        put(&m, ",\0\0\0\0\11\0\11\0\0\2\0", 12);
        CHECK_EQ(in_time("extensions", &m, CALLS), PICTURE_DAMAGED);
    }

    /* Rows of blocks that are wide and full. */
    make_scans(&m, 16000, 8, 20, true);
    CHECK_EQ(in_time("wide scans", &m, CALLS), PICTURE_DONE);

    /* Rows that show nowhere. Without a look at each row of the screen it is half the time. */
    double plain = tall_ms(false), interlaced = tall_ms(true);
    if (interlaced > 1.5 * plain)
        printf("a tall picture takes %.1f ms, and %.1f ms interlaced\n", plain, interlaced);
    CHECK(interlaced <= 1.5 * plain);
}

/* As long and as narrow as a file can say, and more scans than there is room for. */
static void extremes(void)
{
    static const uint32_t sizes[][2] = {{65535, 1}, {1, 65535}, {8, 65535}, {65535, 3}};
    made_t m = {0};
    char name[48];
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        uint32_t w = sizes[i][0], h = sizes[i][1];
        for (int inter = 0; inter < 2; inter++) {
            make_png(&m, w, h, 1, 0, inter, false, true);
            snprintf(name, sizeof name, "PNG %u x %u%s", w, h, inter ? ", interlaced" : "");
            CHECK_EQ(in_time(name, &m, 100000), PICTURE_DONE);
        }
        make_bmp(&m, w, h, 32, false, NULL);
        snprintf(name, sizeof name, "BMP %u x %u", w, h);
        CHECK_EQ(in_time(name, &m, 100000), PICTURE_DONE);
        make_gif(&m, w, h);
        snprintf(name, sizeof name, "GIF %u x %u", w, h);
        CHECK_EQ(in_time(name, &m, 100000), PICTURE_DONE);
        make_jpeg(&m, (jpeg_make_t){w, h, 3, 2, 2, 0, NULL});
        snprintf(name, sizeof name, "JPEG %u x %u", w, h);
        CHECK_EQ(in_time(name, &m, 100000), PICTURE_DONE);
    }
    make_png(&m, 65535, 1, 16, 6, false, false, true);
    CHECK_EQ(in_time("a row that is too long", &m, 1), PICTURE_LARGE);
    make_gif(&m, 20000, 20000);
    CHECK_EQ(in_time("GIF 20000 x 20000", &m, 200), PICTURE_MORE);

    /* Its last rows. Strings of 4,000 colours that show nowhere are work as well. */
    static uint16_t pixels[PIXELS];
    static const picture_view_t end = {20000, 20000, 0, 19865, 0, 0, 240, 135, true};
    make_gif(&m, 20000, 20000);
    card_t card = {m.data, m.size, UINT32_MAX, 0, 0, 0, 0};
    picture_source_t source = {read_card, &card, m.size};
    picture_t *p = malloc(MEMORY);
    CHECK_EQ(picture_open(p, MEMORY, &source), PICTURE_MORE);
    picture_view(p, &end);
    int steps = 1;
    while (picture_step(p, pixels, STEP) == PICTURE_MORE)
        steps++;
    CHECK(steps > 1000);
    free(p);
    free(m.data);
    m = (made_t){0};

    make_scans(&m, 160, 120, 20, false);
    CHECK_EQ(in_time("20 scans", &m, 100000), PICTURE_DONE);
    make_scans(&m, 160, 120, 40, false);
    CHECK_EQ(in_time("40 scans", &m, 100000), PICTURE_DAMAGED);
}

/* Opens a made file and draws all of it at a size. */
static picture_result_t draw_made(const made_t *m, uint32_t fails_at, int32_t w, int32_t h, uint16_t *pixels)
{
    card_t card = {m->data, m->size, fails_at, 0, 0, 0, 0};
    picture_source_t source = {read_card, &card, m->size};
    picture_t *p = malloc(APP_MEMORY);
    picture_view_t v = {w, h, 0, 0, 0, 0, 0, 0, true};
    v.w = (int16_t)(w < PICTURE_W ? w : PICTURE_W);
    v.h = (int16_t)(h < PICTURE_H ? h : PICTURE_H);
    memset(pixels, 0x55, PIXELS * sizeof *pixels);
    CHECK_EQ(picture_open(p, APP_MEMORY, &source), PICTURE_MORE);
    picture_result_t r = show(p, &card, &v, pixels, STEP);
    /* Once more, as what came behind the first scan is known by now. */
    if (r == PICTURE_DONE)
        r = show(p, &card, &v, pixels, STEP);
    uint32_t pw, ph;
    picture_size(p, &pw, &ph);
    CHECK((pw > ph) == (w > h));
    free(p);
    return r;
}

/* What a JPEG may bring behind its first scan. */
static void late_parts(void)
{
    static uint16_t want[PIXELS], pixels[PIXELS];
    made_t m = {0}, k = {0};

    /* A table in the place of one that is in use. */
    make_apart(&m, 200, 130, false);
    make_apart(&k, 200, 130, true);
    CHECK_EQ(draw_made(&m, UINT32_MAX, 200, 130, want), PICTURE_DONE);
    CHECK_EQ(draw_made(&k, UINT32_MAX, 200, 130, pixels), PICTURE_DONE);
    CHECK(!memcmp(want, pixels, sizeof pixels));
    free(m.data);
    free(k.data);

    /* The last bit of the first values. With a coarse table it counts: 3 times 72 are 27 levels. With
     * a fine one the second scan is not even looked for. */
    m = k = (made_t){0};
    make_late_bit(&m, 1600, 1200, 72);
    CHECK_EQ(draw_made(&m, UINT32_MAX, 160, 120, pixels), PICTURE_DONE);
    CHECK_EQ(pixels[60 * PICTURE_W + 80] >> 5 & 63, (128 + 27) >> 2);
    uint32_t second = make_late_bit(&k, 1600, 1200, 16);
    CHECK_EQ(draw_made(&k, second + 1024, 160, 120, pixels), PICTURE_DONE);
    free(m.data);
    free(k.data);

    /* An orientation. The picture is on the screen, so it stays as it is. */
    m = k = (made_t){0};
    make_scans(&m, 16, 1600, 1, false);
    uint32_t at = m.size - 2; /* In front of the second scan. */
    while (m.data[at] != 0xFF || m.data[at + 1] != 0xDA)
        at--;
    put(&k, m.data, at);
    put_marker(&k, 0xE1, 32);
    put(&k, "Exif\0\0II*\0\10\0\0\0\1\0\x12\1\3\0\1\0\0\0\6\0\0\0\0\0\0\0", 32);
    put(&k, m.data + at, m.size - at);
    CHECK_EQ(draw_made(&m, UINT32_MAX, 128, 12800, want), PICTURE_DONE);
    CHECK_EQ(draw_made(&k, UINT32_MAX, 128, 12800, pixels), PICTURE_DONE);
    CHECK(!memcmp(want, pixels, sizeof pixels));
    free(m.data);
    free(k.data);
}

/* A BMP has its last row first. When it ends early, the rows it has are shown. */
static void half_a_bmp(void)
{
    static uint16_t want[PIXELS], pixels[PIXELS];
    made_t m = {0};
    make_bmp(&m, 40, 100, 24, false, NULL);
    CHECK_EQ(draw_made(&m, UINT32_MAX, 40, 100, want), PICTURE_DONE);
    m.size -= 50 * 120;
    CHECK_EQ(draw_made(&m, UINT32_MAX, 40, 100, pixels), PICTURE_DAMAGED);
    CHECK(!memcmp(want + 50 * PICTURE_W, pixels + 50 * PICTURE_W, 50 * PICTURE_W * sizeof *pixels));
    for (int x = 0; x < 40; x++)
        CHECK_EQ(pixels[49 * PICTURE_W + x], 0);
    free(m.data);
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
static void mistakes(int times, int times_made)
{
    static uint8_t data[FILE_MAX_SIZE], copy[FILE_MAX_SIZE];
    uint16_t *pixels = malloc(PIXELS * sizeof *pixels);
    unsigned results[6] = {0};
    for (int i = 0; i < FILES + SAMPLES; i++) {
        uint32_t size = i < FILES ? load(files[i].name, data) : sample(i - FILES, data);
        for (int n = 0; n < (i < FILES ? times : times_made); n++) {
            memcpy(copy, data, size);
            uint32_t early = size < 700 ? size : 700;
            for (uint32_t k = 1 + rnd(4); k; k--) {
                uint32_t at = rnd(3) ? rnd(early) : rnd(size);
                copy[at] = rnd(2) ? (uint8_t)rnd(256) : copy[at] ^ (uint8_t)(1u << rnd(8));
            }
            card_t card = {copy, size, UINT32_MAX, 0, 0, 0, 0};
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
        card_t card = {(const uint8_t *)others[i].head, 16, UINT32_MAX, 0, 0, 0, 0};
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
        mistakes(atoi(argv[1]), atoi(argv[1]));
        TEST_END();
    }
    pixels_of_every_file();
    views();
    ends_early();
    refused();
    samples();
    reads_fail();
    made_to_be_slow();
    extremes();
    late_parts();
    half_a_bmp();
    mistakes(400, 60);
    TEST_END();
}
