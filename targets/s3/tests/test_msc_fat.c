/* A computer formats the card through the drive and changes files, then the
 * system mounts the same card with its own volume code. FAT16, one sector a
 * cluster. With a file name as its argument the image is written there. */
#include "msc_host.h"
#include "../card/blocks.h"
#include "../card/files.h"
#include "sumios/system.h"
#include "test.h"
#include <string.h>

enum { LINKS = 17, ROOT = 1 + 2 * LINKS, DATA = ROOT + 2, CLUSTERS = 4100, SECTORS = DATA + CLUSTERS };
_Static_assert((int)SECTORS == DISK_BLOCKS, "the whole volume is kept");

/* What the computer believes is on the card. It writes from here. */
static uint8_t image[SECTORS][MSC_BLOCK];
static uint8_t content[8 * MSC_BLOCK];
static bool broken_off;

/* The system's own view of the card, once the computer has given it back. */
uint64_t blocks_start(void)
{
    return disk.sectors;
}

bool blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES])
{
    memcpy(bytes, disk.bytes[lba], SD_BYTES);
    return true;
}

bool blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES])
{
    memcpy(disk.bytes[lba], bytes, SD_BYTES);
    return true;
}

bool blocks_write_run(uint32_t lba, const uint8_t *bytes, unsigned count)
{
    memcpy(disk.bytes[lba], bytes, count * SD_BYTES);
    return true;
}

void blocks_stop(void) {}

bool blocks_lent(void)
{
    return false;
}

bool os_time(os_time_t *out)
{
    (void)out;
    return false;
}

static void put(uint8_t *p, uint32_t value, unsigned size)
{
    while (size--) {
        *p++ = value;
        value >>= 8;
    }
}

static void save(uint32_t lba, unsigned count)
{
    while (count && !broken_off) {
        unsigned n = count < 64 ? count : 64;
        answer_t a = host_blocks(true, lba, n, image[lba]);
        broken_off = a.end != HOST_ENDED || a.status;
        lba += n;
        count -= n;
    }
}

static void link_to(unsigned cluster, unsigned next)
{
    for (unsigned copy = 0; copy < 2; ++copy)
        put(image[1 + copy * LINKS + cluster / 256] + cluster % 256 * 2, next, 2);
}

static void save_links(void)
{
    save(1, 1);
    save(1 + LINKS, 1);
}

static void format(void)
{
    memset(image, 0, sizeof image);
    uint8_t *b = image[0];
    memcpy(b, "\xeb\x3c\x90MSDOS5.0", 11);
    put(b + 11, 512, 2);
    b[13] = 1;
    put(b + 14, 1, 2);
    b[16] = 2;
    put(b + 17, 32, 2);
    put(b + 19, SECTORS, 2);
    b[21] = 0xf8;
    put(b + 22, LINKS, 2);
    put(b + 24, 32, 2);
    put(b + 26, 2, 2);
    b[36] = 0x80;
    b[38] = 0x29;
    memcpy(b + 43, "NO NAME    FAT16   ", 19);
    put(b + 510, 0xaa55, 2);
    link_to(0, 0xfff8);
    link_to(1, 0xffff);
    save(0, DATA);
}

static void name(unsigned sector, unsigned slot, const char *alias, unsigned type, unsigned first,
                 unsigned size)
{
    uint8_t *p = image[sector] + slot * 32;
    memset(p, 0, 32);
    memcpy(p, alias, 11);
    p[11] = type;
    put(p + 26, first, 2);
    put(p + 28, size, 4);
}

/* The data first, then both copies of the links, then the name. */
static void add(unsigned sector, unsigned slot, const char *alias, const uint8_t *clusters,
                unsigned seed, unsigned size)
{
    for (unsigned i = 0; i < sizeof content; ++i)
        content[i] = i * 11 + i / 512 + seed;
    unsigned count = (size + 511) / 512;
    for (unsigned i = 0; i < count; ++i) {
        unsigned bytes = size - i * 512 < 512 ? size - i * 512 : 512;
        memcpy(image[DATA + clusters[i] - 2], content + i * 512, bytes);
        save(DATA + clusters[i] - 2, 1);
        link_to(clusters[i], i + 1 < count ? clusters[i + 1] : 0xffff);
    }
    save_links();
    name(sector, slot, alias, 0x20, clusters[0], size);
    save(sector, 1);
}

static bool holds(const char *path, unsigned seed, unsigned size)
{
    static uint8_t bytes[sizeof content];
    os_file_t *f = os_open(path, OS_READ);
    bool same = f && os_read(f, bytes, sizeof bytes) == size;
    for (unsigned i = 0; same && i < size; ++i)
        same = bytes[i] == (uint8_t)(i * 11 + i / 512 + seed);
    return f && os_close(f) && same;
}

static void eject(void)
{
    CHECK_EQ(host_command((uint8_t[6]){0x1b, 0, 0, 0, 2}, 6, false, 0, NULL).status, 0);
    host_pass();
    CHECK(msc_view().ejected);
    host_close();
}

static void there_and_back(const char *file)
{
    uint32_t available, total;
    disk_fill(SECTORS, 0, 2);
    host_open(2);
    format();
    add(ROOT, 0, "NOTES   TXT", (const uint8_t[]){2, 3, 4}, 1, 1500);
    /* A folder with a file in scattered clusters. */
    name(DATA + 8, 0, ".          ", 0x10, 10, 0);
    name(DATA + 8, 1, "..         ", 0x10, 0, 0);
    save(DATA + 8, 1);
    link_to(10, 0xffff);
    save_links();
    name(ROOT, 1, "PHOTOS     ", 0x10, 10, 0);
    save(ROOT, 1);
    add(DATA + 8, 2, "A       JPG", (const uint8_t[]){30, 12, 90, 11}, 2, 2048);
    add(ROOT, 2, "GONE    TXT", (const uint8_t[]){40}, 3, 100);
    /* Deleted, and the first file replaced. */
    image[ROOT][64] = 0xe5;
    save(ROOT, 1);
    link_to(40, 0);
    save_links();
    add(ROOT, 0, "NOTES   TXT", (const uint8_t[]){50, 51}, 4, 1000);
    link_to(2, 0);
    link_to(3, 0);
    link_to(4, 0);
    save_links();
    CHECK(!broken_off);
    eject();
    CHECK(!memcmp(image, disk.bytes, DATA * MSC_BLOCK));

    os_entry_t entry;
    CHECK(holds("/notes.txt", 4, 1000) && holds("/photos/a.jpg", 2, 2048));
    CHECK(!os_look("/gone.txt", &entry) && os_error() == OS_NOT_FOUND);
    CHECK(os_space(&available, &total));
    CHECK_EQ(available, (CLUSTERS - 7) / 2); /* KiB */

    /* The other way: written here, read by the computer. */
    for (unsigned i = 0; i < sizeof content; ++i)
        content[i] = i * 11 + i / 512 + 9;
    os_file_t *f = os_open("/here.txt", OS_WRITE);
    CHECK(f && os_write(f, content, 700) && os_close(f));
    s3_files_release();
    if (file) {
        FILE *out = fopen(file, "wb");
        CHECK(out && fwrite(disk.bytes, sizeof disk.bytes, 1, out) == 1 && !fclose(out));
    }
    host_open(2);
    CHECK_EQ(host_blocks(false, ROOT, 2, image[ROOT]).status, 0);
    unsigned slot = 0;
    while (slot < 32 && memcmp(image[ROOT] + slot * 32, "HERE    TXT", 11))
        ++slot;
    CHECK(slot < 32);
    if (slot < 32) {
        const uint8_t *p = image[ROOT] + slot * 32;
        unsigned first = p[26] | p[27] << 8, size = p[28] | p[29] << 8;
        uint8_t block[MSC_BLOCK];
        CHECK_EQ(size, 700);
        CHECK_EQ(host_blocks(false, DATA + first - 2, 1, block).status, 0);
        CHECK(!memcmp(block, content, MSC_BLOCK));
    }
    eject();
}

static bool pulled(void)
{
    usb_model_event(1u << 12);
    return true;
}

/* The cable comes out at any time while a file is added. What was there
 * stays whole, and the new name appears only with the whole file. */
static unsigned torn(void)
{
    unsigned at = 1, with = 0;
    for (;; at += 3) {
        disk_fill(SECTORS, 0, 3);
        host_open(2);
        broken_off = false;
        format();
        add(ROOT, 0, "NOTES   TXT", (const uint8_t[]){2, 3, 4}, 1, 1500);
        host.cut = pulled;
        host.cut_at = at;
        add(ROOT, 1, "NEW     TXT", (const uint8_t[]){7, 9}, 6, 900);
        bool over = !broken_off;
        host_close();
        CHECK(holds("/notes.txt", 1, 1500));
        os_entry_t entry;
        if (os_look("/new.txt", &entry)) {
            CHECK(holds("/new.txt", 6, 900));
            ++with;
        }
        s3_files_release();
        if (over)
            break;
    }
    CHECK(with);
    return at / 3 + 1;
}

int main(int argc, char **argv)
{
    there_and_back(argc > 1 ? argv[1] : NULL);
    printf("%u cuts while a file was added\n", torn());
    TEST_END();
}
