/* The picture decoders of Files on the card code of the device. Only the card itself is made here: a
 * FAT32 that holds one file, whose sectors are counted. Every one is a command of its own and takes
 * 0.70 ms, docs/hardware.md 10.1.
 *
 *     build/host/test_s3_pictures <picture>...
 *
 * says how long pictures of this computer would keep the card busy. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../components/pictures/src/internal.h"
#include "../../../tests/pictures_made.h"
#include "../../../tests/test.h"
#include "../card/blocks.h"
#include "../card/files.h"
#include "sumios/system.h"

enum { RESERVED = 32, SECTOR_US = 700, STEP = 8000, LIMIT = 1000000, MEMORY = 46408 };

/* The file: a head, zeros, and maybe something far behind it. */
static made_t head, tail;
static uint32_t tail_at, file_size;
static uint32_t span, clusters, table, sectors; /* Sectors of a cluster, and those that were read. */

static uint32_t microseconds(void)
{
    return sectors * SECTOR_US;
}

static void little(uint8_t *to, uint32_t v, int bytes)
{
    for (; bytes--; v >>= 8)
        *to++ = (uint8_t)v;
}

static void copy_part(uint8_t out[SD_BYTES], uint64_t at, const made_t *from, uint64_t start)
{
    for (uint32_t i = 0; i < SD_BYTES; i++)
        if (at + i >= start && at + i - start < from->size)
            out[i] = from->data[at + i - start];
}

bool blocks_read(uint32_t lba, uint8_t out[SD_BYTES])
{
    uint32_t used = (uint32_t)(((uint64_t)file_size + span * SD_BYTES - 1) / (span * SD_BYTES));
    memset(out, 0, SD_BYTES);
    sectors++;
    if (!lba) {
        out[0] = 0xEB;
        little(out + 11, SD_BYTES, 2);
        out[13] = (uint8_t)span;
        little(out + 14, RESERVED, 2);
        out[16] = 1;
        little(out + 32, RESERVED + table + clusters * span, 4);
        little(out + 36, table, 4);
        little(out + 44, 2, 4);
        little(out + 510, 0xAA55, 2);
    } else if (lba >= RESERVED && lba < RESERVED + table) {
        /* The root is cluster 2, the file lies behind it in one piece. */
        uint32_t c = (lba - RESERVED) * 128;
        for (int i = 0; i < 128; i++, c++)
            little(out + 4 * i, c < 3 || c == used + 2 ? 0x0FFFFFFF : c < used + 2 ? c + 1 : 0, 4);
    } else if (lba >= RESERVED + table) {
        uint32_t at = lba - RESERVED - table;
        if (!at) {
            memcpy(out, "PICTURE BIN\x20", 12);
            little(out + 26, 3, 2);
            little(out + 28, file_size, 4);
        } else if (at >= span) {
            uint64_t place = (uint64_t)(at - span) * SD_BYTES;
            copy_part(out, place, &head, 0);
            copy_part(out, place, &tail, tail_at);
        }
    }
    return true;
}

uint64_t blocks_start(void)
{
    return (uint64_t)RESERVED + table + (uint64_t)clusters * span;
}

void blocks_stop(void)
{
}

bool blocks_lent(void)
{
    return false;
}

bool blocks_write(uint32_t lba, const uint8_t from[SD_BYTES])
{
    (void)lba;
    (void)from;
    return false;
}

bool blocks_write_run(uint32_t lba, const uint8_t *from, unsigned count)
{
    (void)lba;
    (void)from;
    (void)count;
    return false;
}

bool os_time(os_time_t *now)
{
    *now = (os_time_t){0};
    return false;
}

static size_t read_file(void *user, uint32_t at, void *data, size_t size)
{
    return os_seek(user, at) ? os_read(user, data, size) : 0;
}

/* Puts the file on a card, opens it and draws it small, and one to one in its corners. Counts what each
 * call takes of the card, and whether the decoder knows. Gives the worst result and how long the
 * longest step was. At most `steps` for each view. */
static picture_result_t show(const char *name, uint32_t sectors_of_cluster, int steps, uint32_t *longest)
{
    static uint16_t pixels[PICTURE_W * PICTURE_H];
    static _Alignas(8) uint8_t memory[MEMORY];
    picture_t *p = (picture_t *)(void *)memory;
    span = sectors_of_cluster;
    clusters = file_size / SD_BYTES / span + 70000; /* Enough for a FAT32. */
    table = (clusters + 129) / 128;
    os_file_t *file = os_open("/PICTURE.BIN", OS_READ);
    CHECK(file);
    picture_source_t source = {read_file, file, file_size};
    sectors = 0;
    picture_result_t r = picture_open(p, MEMORY, &source), worst = PICTURE_DONE;
    uint32_t opened = microseconds(), most = 0, w = 0, h = 0, unknown = 0;
    uint64_t all = opened;
    if (r == PICTURE_MORE)
        picture_size(p, &w, &h);
    else
        worst = r;
    for (int k = 0; k < 4 && w; k++) {
        picture_view_t v = {(int32_t)w, (int32_t)h, 0, 0, 0, 0, 0, 0, true};
        if (!k) { /* Fitted, as Files does it. */
            bool wide = (uint64_t)w * PICTURE_H > (uint64_t)h * PICTURE_W;
            v.width = w <= PICTURE_W && h <= PICTURE_H ? v.width : wide ? PICTURE_W : (int32_t)(w * PICTURE_H / h);
            v.height = w <= PICTURE_W && h <= PICTURE_H ? v.height : wide ? (int32_t)(h * PICTURE_W / w) : PICTURE_H;
            v.width += !v.width;
            v.height += !v.height;
        }
        v.w = (int16_t)(v.width < PICTURE_W ? v.width : PICTURE_W);
        v.h = (int16_t)(v.height < PICTURE_H ? v.height : PICTURE_H);
        v.left = k & 1 ? v.width - v.w : 0;
        v.top = k == 2 ? v.height - v.h : 0;
        sectors = 0;
        picture_view(p, &v);
        most = microseconds() > most ? microseconds() : most;
        all += microseconds();
        r = PICTURE_MORE;
        for (int i = 0; i < steps && r == PICTURE_MORE; i++) {
            sectors = 0;
            r = picture_step(p, pixels, STEP);
            uint32_t took = microseconds();
            most = took > most ? took : most;
            all += took;
            /* The first cluster is not the first of its sector of the table, hence one more. */
            int32_t hidden = (int32_t)took - (STEP - p->work) - SECTOR_US;
            unknown = hidden > (int32_t)unknown ? (uint32_t)hidden : unknown;
        }
        worst = r > worst || r == PICTURE_MORE ? r : worst;
    }
    if (steps > 100000 || opened > LIMIT || most > STEP + LIMIT)
        printf("%s, %.1f MB in clusters of %u KB: opened in %.1f ms, a step takes up to %.1f ms, all %.2f s\n",
               name, file_size / 1e6, span / 2, opened / 1e3, most / 1e3, (double)all / 1e6);
    CHECK(opened <= LIMIT);
    CHECK(most <= STEP + LIMIT);
    if (span == 8 && unknown)
        printf("%s: a step takes %.1f ms more than the decoder knows\n", name, unknown / 1e3);
    CHECK(span != 8 || !unknown);
    os_close(file);
    s3_files_release(); /* The next one is on another card. */
    if (longest)
        *longest = most;
    return worst;
}

static void done(void)
{
    free(head.data);
    free(tail.data);
    head = tail = (made_t){0};
    tail_at = 0;
}

/* Pictures as they are. The steps end soon after their work. */
static void ordinary(void)
{
    static const char *const names[] = {"JPEG", "PNG", "GIF", "BMP", "BMP from the top", "progressive JPEG"};
    for (int i = 0; i < 6; i++)
        for (uint32_t s = 8; s <= 64; s *= 8) {
            uint32_t most;
            if (i == 0)
                make_jpeg(&head, (jpeg_make_t){6000, 4000, 3, 2, 2, 0, NULL});
            else if (i == 1)
                make_png(&head, 1600, 1000, 8, 2, false, false, false);
            else if (i == 2)
                make_gif(&head, 5000, 5000);
            else if (i < 5)
                make_bmp(&head, 3000, 2200, 24, i == 4, NULL);
            else
                make_scans(&head, 3000, 2000, 6, false);
            file_size = head.size;
            CHECK_EQ(show(names[i], s, 100000, &most), PICTURE_DONE);
            CHECK(most <= STEP + 20000);
            done();
        }
}

/* Good ones that hardly anybody has. A BMP has its last row first, so nothing of it is refused when
 * its rows are read in the order of the file. */
static void giants(void)
{
    static const uint32_t sizes[][3] = {{12000, 6700, 24}, {40000, 30000, 24}, {65000, 65000, 1}};
    for (int i = 0; i < 3; i++) {
        uint32_t w = sizes[i][0], h = sizes[i][1], depth = sizes[i][2], most;
        put(&head, "BM", 2);
        put_little(&head, 0, 8);
        put_little(&head, 14 + 40 + 1024, 4);
        put_little(&head, 40, 4);
        put_little(&head, w, 4);
        put_little(&head, h, 4);
        put_little(&head, 1 | depth << 16, 4);
        put_bytes(&head, 0, 24);
        file_size = 14 + 40 + 1024 + (w * depth + 31) / 32 * 4 * h;
        picture_result_t r = show("giant BMP", 8, 300, &most);
        CHECK(r == PICTURE_DONE || r == PICTURE_MORE);
        CHECK(most <= STEP + 20000);
        done();
    }
}

/* Files that would keep the card busy for seconds in one call. */
static void made_to_be_slow(void)
{
    /* A chunk of 4 GB in front of the pixels. */
    put_png(&head, 100, 100, 8, 2, false);
    put_big(&head, 0xFFFFFF00u - 1000, 4);
    put(&head, "junk", 4);
    tail_at = head.size + 0xFFFFFF00u - 1000 + 4;
    put_chunk(&tail, "IDAT", "x\1\0", 3);
    file_size = tail_at + tail.size;
    CHECK_EQ(show("PNG with a chunk of 4 GB", 8, 3000, NULL), PICTURE_DAMAGED);
    done();

    /* Comments, megabytes of them. */
    put(&head, "GIF89a\11\0\11\0\200\0\0\0\0\0\0\0\0", 19);
    for (int i = 0; i < 9995; i++) {
        put(&head, "!\376\377", 3);
        put_bytes(&head, 1, 255);
        put_byte(&head, 0);
    }
    put(&head, ",\0\0\0\0\11\0\11\0\0\2\0", 12);
    file_size = head.size;
    CHECK_EQ(show("GIF full of comments", 8, 3000, NULL), PICTURE_DAMAGED);
    done();
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        FILE *in = fopen(argv[i], "rb");
        static uint8_t part[65536];
        for (size_t n; in && (n = fread(part, 1, sizeof part, in));)
            put(&head, part, (uint32_t)n);
        if (in)
            fclose(in);
        file_size = head.size;
        printf("%d ", show(argv[i], 8, 100001, NULL));
        done();
    }
    if (argc > 1)
        TEST_END();
    ordinary();
    giants();
    made_to_be_slow();
    TEST_END();
}
