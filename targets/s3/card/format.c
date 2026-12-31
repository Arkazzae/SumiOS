/* One MBR partition, two FAT copies and an empty root directory. */
#include "format.h"
#include "volume.h"
#include <string.h>

enum { FIRST = 2048, CLEAR = 4, COPIES = 2 };

bool card_plan(card_plan_t *p, uint64_t sectors)
{
    if (sectors < 8192 || sectors > (UINT64_C(1) << 32))
        return false;
    bool wide = sectors >= 1024 * 1024;
    *p = (card_plan_t){.length = (uint32_t)(sectors - FIRST),
                       .wide = wide,
                       .reserved = wide ? 32 : 1,
                       .root = wide ? 0 : 32};
    /* Keep FAT16 below the FAT32 threshold. On SDHC and SDXC use at
     * most 32 KiB per cluster. Leave room for entries 0 and 1. */
    unsigned span = wide ? 8 : 1;
    while (span < 64 && sectors / span >= (wide ? 524288u : 65525u))
        span *= 2;
    uint32_t entries = wide ? 128 : 256;
    uint64_t usable = p->length - p->reserved - p->root;
    unsigned per = entries * span + COPIES;
    p->fat = (uint32_t)((usable + 2 * span + per - 1) / per);
    p->clusters = (uint32_t)((usable - COPIES * p->fat) / span);
    p->span = (uint8_t)span;
    if (wide)
        p->root = p->span;
    p->steps = CLEAR + p->reserved + COPIES * p->fat + p->root + 1;
    return p->fat * entries >= p->clusters + 2 &&
           (wide ? p->clusters >= 65525 && p->clusters < 0x0ffffff5
                 : p->clusters >= 4085 && p->clusters < 65525);
}

static void boot(const card_plan_t *p, uint32_t serial, uint8_t *b)
{
    b[0] = 0xeb;
    b[1] = p->wide ? 0x58 : 0x3c;
    b[2] = 0x90;
    memcpy(b + 3, "MSDOS5.0", 8);
    fat_put(b + 11, SD_BYTES, 2);
    b[13] = p->span;
    b[14] = p->reserved;
    b[16] = COPIES;
    if (p->length < 65536)
        fat_put(b + 19, p->length, 2);
    else
        fat_put(b + 32, p->length, 4);
    b[21] = 0xf8;
    b[24] = 63;
    b[26] = 255;
    fat_put(b + 28, FIRST, 4);
    if (p->wide) {
        fat_put(b + 36, p->fat, 4);
        b[44] = 2;
        b[48] = 1;
        b[50] = 6;
    } else {
        fat_put(b + 17, p->root * 16, 2);
        fat_put(b + 22, p->fat, 2);
    }
    uint8_t *ext = b + (p->wide ? 64 : 36);
    ext[0] = 0x80;
    ext[2] = 0x29;
    fat_put(ext + 3, serial, 4);
    memcpy(ext + 7, "NO NAME    ", 11);
    memcpy(ext + 18, p->wide ? "FAT32   " : "FAT16   ", 8);
    fat_put(b + 510, 0xaa55, 2);
}

uint32_t card_metadata(const card_plan_t *p, uint32_t step, uint32_t serial, uint8_t b[SD_BYTES])
{
    memset(b, 0, SD_BYTES);
    /* Invalidate the old boot record, both GPT headers and the backup
     * of a partitionless FAT32 volume before creating the new FAT. */
    if (step < CLEAR)
        return step < 2 ? step : step == 2 ? 6 : p->length + (FIRST - 1);
    if (step == p->steps - 1) {
        uint8_t *part = b + 446;
        memcpy(part + 1, "\x20\x21\x00", 3);
        part[4] = p->wide ? 0x0c : 0x0e;
        memcpy(part + 5, "\xfe\xff\xff", 3);
        fat_put(part + 8, FIRST, 4);
        fat_put(part + 12, p->length, 4);
        fat_put(b + 510, 0xaa55, 2);
        return 0;
    }
    uint32_t rel = step - CLEAR;
    if (!rel || (p->wide && rel == 6)) {
        boot(p, serial, b);
    } else if (p->wide && (rel == 1 || rel == 7)) {
        fat_put(b, 0x41615252, 4);
        fat_put(b + 484, 0x61417272, 4);
        fat_put(b + 488, p->clusters - 1, 4);
        b[492] = 3;
        fat_put(b + 510, 0xaa55, 2);
    } else if (rel == p->reserved || rel == p->reserved + p->fat) {
        if (p->wide) {
            fat_put(b, 0x0ffffff8, 4);
            fat_put(b + 4, 0x0fffffff, 4);
            fat_put(b + 8, 0x0fffffff, 4);
        } else {
            fat_put(b, 0xfffffff8, 4);
        }
    }
    return FIRST + rel;
}
