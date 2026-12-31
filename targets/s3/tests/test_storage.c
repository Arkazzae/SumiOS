/* A quick format over the SPI model, mounted again through the SDK. */
#include "../card/blocks.h"
#include "../card/fat.h"
#include "../card/files.h"
#include "../card/format.h"
#include "../card/storage.h"
#include "card_model.h"
#include "sumios/system.h"
#include "test.h"
#include <string.h>

/* The metadata and first files fit here even on the 32 GiB model. */
static uint8_t disk[20000][512], last[512];
static bool corrupt;

bool os_time(os_time_t *time)
{
    (void)time;
    return false;
}

static uint8_t *sector(uint32_t lba)
{
    if (lba == (model.standard ? 16384u : 67108864u) - 1)
        return last;
    CHECK(lba < sizeof disk / sizeof *disk);
    return disk[lba < sizeof disk / sizeof *disk ? lba : 0];
}

bool model_sector(uint32_t lba, uint8_t out[512])
{
    memcpy(out, sector(lba), 512);
    if (corrupt && model.writes)
        out[10] ^= 1;
    return true;
}

static bool program(uint32_t lba, const uint8_t bytes[512])
{
    memcpy(sector(lba), bytes, 512);
    return true;
}

static void geometry(uint64_t sectors)
{
    card_plan_t p;
    uint8_t data[512];
    uint32_t lba = 0;
    fat_volume_t v;
    CHECK(card_plan(&p, sectors));
    CHECK_EQ(card_metadata(&p, p.steps - 1, 123, data), 0);
    CHECK_EQ(fat_mount(&v, &lba, &sectors, data), FAT_READ);
    CHECK_EQ(sectors, p.length);
    CHECK_EQ(card_metadata(&p, 4, 123, data), lba);
    CHECK_EQ(fat_mount(&v, &lba, &sectors, data), FAT_MATCH);
    CHECK_EQ(v.wide, p.wide);
    CHECK_EQ(v.clusters, p.clusters);
    CHECK_EQ(v.copies, 2);
    CHECK_EQ(v.fat_sectors, p.fat);
    CHECK_EQ(card_metadata(&p, p.steps - 2, 123, data), (p.wide ? v.data : v.root) + p.root - 1);
    CHECK((uint64_t)v.data + (uint64_t)v.span * v.clusters <= lba + sectors);
}

static uint32_t now;
static link_memory_t memory;

static void complete(void)
{
    unsigned steps = 0;
    while (memory.state == LINK_SD_COUNTING || memory.state == LINK_SD_FORMATTING) {
        uint8_t before = memory.progress;
        storage_step(&memory, ++now);
        CHECK(memory.progress >= before && memory.progress <= 100);
        if (++steps > 200000) {
            CHECK(false);
            break;
        }
    }
    CHECK(!blocks_lent() && !model.started && !model.fault);
}

static void fresh(bool standard)
{
    model = (card_model_t){.standard = standard, .serial = 701, .program = program};
    memset(disk, 0x7d, sizeof disk);
    memset(last, 0x7d, sizeof last);
    storage_look(&memory);
    CHECK_EQ(memory.state, LINK_SD_OTHER);
    CHECK_EQ(memory.target, standard ? 16 : 32);
    CHECK_EQ(memory.capacity, standard ? 8192 : 32 * 1024 * 1024);
    CHECK_EQ(model.writes, 0);
}

static void format(bool standard)
{
    fresh(standard);
    card_plan_t p;
    CHECK(card_plan(&p, memory.capacity * 2));
    storage_format(&memory, now);
    CHECK(memory.state == LINK_SD_FORMATTING && blocks_lent());
    CHECK(!blocks_start() && !blocks_reserve(true));
    complete();
    CHECK_EQ(memory.state, LINK_SD_DONE);
    CHECK_EQ(memory.progress, 100);
    CHECK_EQ(memory.fat, standard ? 16 : 32);
    CHECK_EQ(model.writes, p.steps);
    CHECK_EQ(memory.free, (p.clusters - p.wide) * p.span / 2);
    CHECK_EQ(memory.total, p.clusters * p.span / 2);
    CHECK_EQ(last[0], 0);
    CHECK_EQ(disk[19800][0], 0x7d); /* Quick, no overwrite of file data. */
    CHECK(!memcmp(disk[2048 + p.reserved], disk[2048 + p.reserved + p.fat], p.fat * 512u));
    if (p.wide)
        CHECK(!memcmp(disk[2048], disk[2054], 1024));
    uint32_t before = memory.free;
    os_file_t *f = os_open("/hello.txt", OS_WRITE);
    uint8_t block[1024] = "hello";
    CHECK(f && os_write(f, block, sizeof block) && os_close(f));
    s3_files_release();
    storage_look(&memory);
    CHECK_EQ(memory.state, standard ? LINK_SD_COUNTING : LINK_SD_READY);
    storage_cancel_count(&memory);
    CHECK(!model.started);
    storage_look(&memory);
    complete();
    CHECK_EQ(memory.state, LINK_SD_READY);
    CHECK(memory.free < before);
    os_entry_t entry;
    CHECK(os_look("/hello.txt", &entry) && entry.size == sizeof block);
    s3_files_release();
    storage_format(&memory, now);
    complete();
    CHECK_EQ(memory.state, LINK_SD_DONE);
    CHECK(!os_look("/hello.txt", &entry));
    s3_files_release();
}

static void refuse(void)
{
    fresh(true);
    model.serial++;
    storage_format(&memory, now);
    complete();
    CHECK_EQ(memory.state, LINK_SD_CHANGED);
    CHECK_EQ(model.writes, 0);

    model.no_cid = true;
    storage_look(&memory);
    CHECK(!memory.target);
    storage_format(&memory, now);
    CHECK(memory.state != LINK_SD_FORMATTING && !model.writes);
    model.disconnected = true;
    storage_look(&memory);
    CHECK_EQ(memory.state, LINK_SD_ABSENT);

    fresh(true);
    CHECK(blocks_reserve(true));
    storage_format(&memory, now);
    CHECK_EQ(memory.state, LINK_SD_BUSY);
    CHECK(!model.writes && blocks_reserve(false));
    CHECK(blocks_lend(true));
    storage_look(&memory);
    CHECK_EQ(memory.state, LINK_SD_BUSY);
    CHECK(blocks_lent() && blocks_lend(false));

    fresh(true);
    model.fail_write = 15;
    storage_format(&memory, now);
    complete();
    CHECK_EQ(memory.state, LINK_SD_FAILED);
    CHECK_EQ(model.writes, 15);
    CHECK_EQ(fat_le16(disk[0] + 510), 0);
    fresh(true);
    corrupt = true;
    storage_format(&memory, now);
    complete();
    CHECK_EQ(memory.state, LINK_SD_FAILED);
    CHECK_EQ(model.writes, 1);
    corrupt = false;
}

int main(void)
{
    storage_init(&memory);
    CHECK(memory.ram > memory.arena && memory.page == 64 && memory.stack);
    const uint64_t max = UINT64_C(1) << 32;
    card_plan_t p;
    CHECK(!card_plan(&p, 8191) && !card_plan(&p, max + 1));
    for (uint64_t size = 8192; size <= max; size *= 2) {
        geometry(size);
        if (size > 8192)
            geometry(size - 1);
    }
    now = UINT32_MAX - 100;
    format(true);
    format(false);
    refuse();
    TEST_END();
}
