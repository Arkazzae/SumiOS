#include "card_disk.h"
#include "card_model.h"
#include <string.h>

card_disk_t disk;

static void put(uint8_t *p, uint32_t v, unsigned bytes)
{
    while (bytes--) {
        *p++ = v;
        v >>= 8;
    }
}

static void file(uint8_t *entry, unsigned cluster)
{
    memcpy(entry, "SUMI-L~1APP", 11);
    put(entry + 26, cluster, 2);
    put(entry + 28, disk.size, 4);
}

bool model_sector(uint32_t lba, uint8_t out[512])
{
    unsigned width = disk.wide ? 4 : 2;
    unsigned reserved = disk.wide ? 32 : 1;
    unsigned length = disk.wide ? 1024 : 64;
    unsigned total = disk.wide ? 131072 : 16384;
    unsigned root = reserved + 2 * length;
    unsigned data = root + (disk.wide ? 0 : 32);
    unsigned count = (disk.size + 511) / 512;
    memset(out, 0, 512);
    if (disk.partition) {
        if (!lba) {
            out[450] = disk.wide ? 12 : 6;
            put(out + 454, 2048, 4);
            put(out + 458, total, 4);
            put(out + 510, 0xaa55, 2);
            return true;
        }
        if (lba < 2048)
            return false;
        lba -= 2048;
    }
    if (!lba) {
        out[0] = 0xeb;
        put(out + 11, 512, 2);
        out[13] = 1;
        put(out + 14, reserved, 2);
        out[16] = 2;
        if (disk.wide) {
            put(out + 32, total, 4);
            put(out + 36, length, 4);
            put(out + 40, 0x81, 2); /* Use the second FAT. */
            put(out + 44, 2, 4);
        } else {
            put(out + 17, 512, 2);
            put(out + 19, total, 2);
            put(out + 22, length, 2);
        }
        put(out + 510, 0xaa55, 2);
    } else if (lba == root) {
        memcpy(out, "APPS       ", 11);
        out[11] = 16;
        out[26] = 3;
        if (disk.update || disk.native) {
            file(out + 32, 8);
            memcpy(out + 32, disk.native ? "SUMIOS  S3U" : "SUMIOS  UPD", 11);
        }
    } else if (lba >= reserved + (disk.wide ? length : 0) &&
               lba < reserved + (disk.wide ? 2 * length : length)) {
        unsigned per = 512 / width;
        unsigned first = (lba - reserved - (disk.wide ? length : 0)) * per;
        if (!first) {
            put(out + 3 * width, 6, width);
            put(out + 6 * width, 0xffffffff, width);
            put(out + 7 * width, 0xffffffff, width);
        }
        for (unsigned i = first ? (first - 8) / 2 : 0; i < count; ++i) {
            unsigned c = 8 + 2 * i;
            if (c >= first + per)
                break;
            put(out + (c - first) * width, i + 1 == count ? 0xffffffff : c + 2, width);
        }
    } else if (lba == data + 1) {
        memset(out, 0xe5, 512);
    } else if (lba == data + 4) {
        file(out, 4);
        out[11] = 15; /* LFN */
        file(out + 32, 4);
        out[32 + 11] = 16; /* Directory */
        file(out + 64, 4);
        out[64 + 8] = 'T'; /* Other extension */
        if (disk.duplicate)
            file(out + 96, 7);
        file(out + (disk.duplicate ? 128 : 96), 8);
    } else if (lba == data + 5 && disk.duplicate) {
        memset(out, 0xa5, 512);
    } else if (lba >= data + 6 && (lba - data - 6) % 2 == 0) {
        uint32_t start = (lba - data - 6) / 2 * 512;
        if (start >= disk.size)
            return false;
        unsigned n = disk.size - start;
        memcpy(out, disk.bytes + start, n < 512 ? n : 512);
    } else {
        return false;
    }
    return true;
}
