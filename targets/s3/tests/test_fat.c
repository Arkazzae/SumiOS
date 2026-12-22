#include "test.h"
#include "card_disk.h"
#include "card_model.h"
#include "../card/fat.h"
#include <string.h>

static uint8_t input[15001], output[sizeof input + 1];
static fat_t f;

static enum fat_result run(unsigned change, unsigned at, unsigned value)
{
    enum fat_result result = FAT_READ;
    uint8_t b[512];
    for (unsigned i = 1; i < 600 && result == FAT_READ; ++i) {
        CHECK(f.lba < 67108864);
        if (!model_sector(f.lba, b))
            return FAT_INVALID;
        if (i == change)
            b[at] = value;
        result = fat_feed(&f, b);
    }
    CHECK(result != FAT_READ);
    return result;
}

static enum fat_result check(unsigned n, unsigned at, unsigned value)
{
    fat_begin(&f, 67108864, output, disk.size);
    return run(n, at, value);
}

static bool consume(void *context, const uint8_t *sector, unsigned size)
{
    unsigned *used = context;
    if (*used + size > disk.size || size > 512 || !size)
        return false;
    CHECK(!memcmp(input + *used, sector, size));
    *used += size;
    return true;
}

static void stream(void)
{
    unsigned used = 0;
    fat_stream(&f, 67108864, "SUMIOS  UPD", disk.size, consume, &used);
    CHECK_EQ(run(0, 0, 0), FAT_EMPTY);
    CHECK_EQ(used, 0);
    disk.update = true;
    fat_stream(&f, 67108864, "SUMIOS  UPD", disk.size, consume, &used);
    CHECK_EQ(run(0, 0, 0), FAT_MATCH);
    CHECK_EQ(used, disk.size);
    fat_stream(&f, 67108864, "SUMIOS  UPD", disk.size, consume, &used);
    CHECK_EQ(run(0, 0, 0), FAT_REJECTED); /* sink stopped */
    fat_stream(&f, 67108864, "SUMIOS  UPD", disk.size - 1, consume, &used);
    CHECK_EQ(run(0, 0, 0), disk.size == 1 ? FAT_INVALID : FAT_REJECTED);
    disk.update = false;
}

int main(void)
{
    for (unsigned j = 0; j < sizeof input; ++j)
        input[j] = j * 7 + j / 233;
    const unsigned sizes[] = {1, 511, 512, 513, 2020, 14840, sizeof input};
    for (unsigned i = 0; i < 4; ++i) {
        disk = (card_disk_t){.bytes = input, .wide = i & 1, .partition = i & 2};
        for (unsigned n = 0; n < sizeof sizes / sizeof *sizes; ++n) {
            disk.size = sizes[n];
            memset(output, 0x31, sizeof output);
            CHECK_EQ(check(0, 0, 0), FAT_MATCH);
            CHECK_EQ(f.copied, disk.size);
            CHECK(!memcmp(input, output, disk.size));
            CHECK_EQ(output[disk.size], 0x31);
            fat_more(&f);
            CHECK_EQ(run(0, 0, 0), FAT_EMPTY);
            stream();
        }
    }
    CHECK_EQ(check(1, 461, 0xff), FAT_INVALID);
    CHECK_EQ(check(1, 450, 7), FAT_INVALID);
    CHECK_EQ(check(2, 40, 0x82), FAT_INVALID);
    CHECK_EQ(check(2, 44, 1), FAT_INVALID);
    CHECK_EQ(check(2, 37, 1), FAT_INVALID);
    disk = (card_disk_t){.bytes = input, .size = 400, .duplicate = true};
    CHECK_EQ(check(0, 0, 0), FAT_MATCH);
    CHECK_EQ(output[0], 0xa5);
    fat_more(&f);
    CHECK_EQ(run(0, 0, 0), FAT_MATCH);
    CHECK(!memcmp(input, output, disk.size));
    disk.duplicate = false;
    /* exFAT whose boot code happens to read as a partition table. */
    uint8_t b[512] = "\xeb\x76\x90" "EXFAT   ";
    b[450] = 12;
    b[454] = 1;
    b[458] = 100;
    b[510] = 0x55;
    b[511] = 0xaa;
    fat_begin(&f, 67108864, output, disk.size);
    CHECK_EQ(fat_feed(&f, b), FAT_INVALID);
    memset(b + 3, 0, 8);
    fat_begin(&f, 67108864, output, disk.size);
    CHECK_EQ(fat_feed(&f, b), FAT_READ);
    CHECK_EQ(check(1, 510, 0), FAT_INVALID);
    CHECK_EQ(check(1, 13, 3), FAT_INVALID);
    CHECK_EQ(check(1, 22, 1), FAT_INVALID);
    CHECK_EQ(check(1, 16, 0), FAT_INVALID);
    CHECK_EQ(check(2, 11, 0), FAT_EMPTY);
    CHECK_EQ(check(2, 26, 1), FAT_INVALID);
    CHECK_EQ(check(4, 6, 3), FAT_INVALID); /* Directory loop */
    CHECK_EQ(check(5, 96, 0xe5), FAT_EMPTY);
    CHECK_EQ(check(5, 96 + 26, 0), FAT_INVALID);
    CHECK_EQ(check(7, 16, 0xf7), FAT_INVALID); /* Bad cluster */
    disk.size = 2020;
    CHECK_EQ(check(7, 16, 8), FAT_INVALID); /* File loop */
    CHECK_EQ(check(7, 16, 0), FAT_INVALID);
    fat_begin(&f, 16383, output, disk.size);
    CHECK_EQ(run(0, 0, 0), FAT_INVALID);
    TEST_END();
}
