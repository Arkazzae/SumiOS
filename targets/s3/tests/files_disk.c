/* Synthetic FAT16 superfloppy or FAT32 partition. One long name straddles
 * a fragmented directory chain. No connection to a physical SPI bus. */
#include "files_disk.h"
#include <string.h>

files_disk_t files_disk;

static void put(uint8_t *p, uint32_t value, unsigned size)
{
    while (size--) {
        *p++ = value;
        value >>= 8;
    }
}

static void entry(uint8_t *p, const char *alias, unsigned first, unsigned size, bool dir)
{
    memset(p, 0, 32);
    memcpy(p, alias, 11);
    p[11] = dir ? 16 : 32;
    put(p + 22, 12 * 2048 + 34 * 32 + 28, 2);
    put(p + 24, 46 * 512 + 12 * 32 + 19, 2);
    put(p + 26, first, 2);
    put(p + 28, size, 4);
}

static void part(uint8_t *p, unsigned id, const char *alias, const uint16_t *text)
{
    memset(p, 0, 32);
    p[0] = id;
    p[11] = 15;
    for (unsigned j = 0; j < 11; ++j)
        p[13] = (p[13] & 1 ? 128 : 0) + p[13] / 2 + alias[j];
    for (unsigned j = 0; j < 13; ++j)
        put(p + (j < 5 ? 1 : j < 11 ? 4 : 6) + j * 2, text[j], 2);
}

static bool program(uint32_t lba, const uint8_t bytes[512])
{
    files_disk_t *d = &files_disk;
    if (lba <= d->start || lba - d->start >= d->sectors)
        return false;
    lba -= d->start;
    if (lba < d->reserved) {
        if (lba != 1)
            return false;
        memcpy(d->info, bytes, 512);
    } else if (lba < d->reserved + 2 * d->fat_size) {
        uint32_t at = (lba - d->reserved) % d->fat_size;
        if (at >= TEST_FAT)
            return false;
        memcpy(d->fat[(lba - d->reserved) / d->fat_size] + at * 512, bytes, 512);
    } else if (lba < d->data) {
        memcpy(d->root[lba + 2 - d->data], bytes, 512);
    } else {
        unsigned i = lba - d->data + 2;
        if (i >= TEST_CLUSTERS)
            return false;
        memcpy(d->cluster[i], bytes, 512);
    }
    return true;
}

void files_fixture(bool wide)
{
    model = (card_model_t){.standard = !wide, .program = program};
    files_disk_t *d = &files_disk;
    memset(d, 0, sizeof *d);
    d->wide = wide;
    d->start = wide ? 2048 : 0;
    d->sectors = wide ? 131072 : 16384;
    d->reserved = wide ? 32 : 1;
    d->fat_size = wide ? 1024 : 64;
    d->data = d->reserved + d->fat_size * 2 + (wide ? 0 : 2);
    uint8_t *b = d->boot;
    b[0] = 0xeb;
    put(b + 11, 512, 2);
    b[13] = 1;
    put(b + 14, d->reserved, 2);
    b[16] = 2;
    put(b + 510, 0xaa55, 2);
    if (wide) {
        put(b + 32, d->sectors, 4);
        put(b + 36, d->fat_size, 4);
        b[40] = 0x81;
        b[44] = 2;
        b[48] = 1;
        put(d->info, 0x41615252, 4);
        put(d->info + 484, 0x61417272, 4);
        put(d->info + 488, (TEST_FAT > 1 ? TEST_CLUSTERS - 2 : d->sectors - d->data) - 6, 4);
        put(d->info + 492, 8, 4);
        put(d->info + 508, 0xaa550000, 4);
    } else {
        put(b + 17, 32, 2);
        put(b + 19, d->sectors, 2);
        put(b + 22, d->fat_size, 2);
    }
    unsigned width = wide ? 4 : 2;
    for (unsigned i = 0; i < 8; ++i)
        put(d->fat[1] + width * i, i == 3 || i == 4 ? i + 3 : UINT32_MAX, width);
    if (!wide)
        memcpy(d->fat[0], d->fat[1], sizeof d->fat[0]);
    uint8_t *root = wide ? d->cluster[2] : d->root[0];
    entry(root, "DOCS       ", 3, 0, true);
    entry(root + 32, "INFO    TXT", 5, 15, false);
    root[32 + 12] = 24;
    entry(root + 64, "EMPTY   TXT", 0, 0, false);
    static const uint16_t vpn[13] = {'v','p','n',0,65535,65535,65535,65535,65535,65535,65535,65535,65535};
    part(root + 96, 65, "PUBLIC     ", vpn);
    entry(root + 128, "PUBLIC     ", 3, 0, true);
    entry(root + 160, "CHAT    TXT", 5, 15, false);
    memcpy(d->cluster[5], "Witaj, SumiOS!\n", 15);
    memset(d->cluster[3], 0xe5, 512);
    entry(d->cluster[3], ".          ", 3, 0, true);
    entry(d->cluster[3] + 32, "..         ", 0, 0, true);
    static const uint16_t name[26] = {
        'D','z','i','e','n','n','i','k',' ',0x142,'o','d','z','i',' ',0xd83c,0xdf32,
        '.','t','x','t',0,65535,65535,65535,65535,
    };
    part(d->cluster[3] + 480, 66, "DZIENN~1TXT", name + 13);
    part(d->cluster[6], 1, "DZIENN~1TXT", name);
    entry(d->cluster[6] + 32, "DZIENN~1TXT", 4, 529, false);
    memset(d->cluster[4], 'a', 511);
    d->cluster[4][511] = '\n';
    memcpy(d->cluster[7], "Drugi fragment.\n\n", 17);
}

bool model_sector(uint32_t lba, uint8_t out[512])
{
    files_disk_t *d = &files_disk;
    memset(out, 0, 512);
    if (!lba && d->start) {
        out[450] = 12;
        put(out + 454, d->start, 4);
        put(out + 458, d->sectors, 4);
        put(out + 510, 0xaa55, 2);
        return true;
    }
    if (lba < d->start || lba - d->start >= d->sectors)
        return false;
    lba -= d->start;
    if (!lba)
        memcpy(out, d->boot, 512);
    else if (lba < d->reserved) {
        if (lba == 1)
            memcpy(out, d->info, 512);
    } else if (lba < d->reserved + 2 * d->fat_size) {
        uint32_t at = (lba - d->reserved) % d->fat_size;
        if (at < TEST_FAT)
            memcpy(out, d->fat[(lba - d->reserved) / d->fat_size] + at * 512, 512);
        else if (TEST_FAT > 1)
            memset(out, 0xff, 512);
    } else if (lba < d->data) {
        memcpy(out, d->root[lba + 2 - d->data], 512);
    } else if (lba - d->data + 2 < TEST_CLUSTERS) {
        memcpy(out, d->cluster[lba - d->data + 2], 512);
    }
    return true;
}

#ifdef HOST
/* The desktop preview never talks to physical I2C. */
#include "../bus.h"
bool s3_bus_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t count)
{
    (void)reg;
    return address == 0x18 && data && count == 1;
}

bool s3_bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t count)
{
    (void)address;
    (void)reg;
    (void)data;
    (void)count;
    return false;
}
#endif
