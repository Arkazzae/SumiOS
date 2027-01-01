/* See ram_card.h. */
#include "ram_card.h"
#include <string.h>
#include "../card/blocks.h"

ram_card_t ram_card;

enum {
    COPY = 1,                      /* first sector of each FAT copy */
    ROOT = COPY + 2 * RAM_FAT,     /* root directory */
    DATA = ROOT + RAM_ROOT,        /* cluster 2 */
    CLUSTERS = 4100,
    SECTORS = DATA + CLUSTERS,
    BAD = 0xfff7,
};

static void put(uint8_t *p, uint32_t value, unsigned size)
{
    while (size--) {
        *p++ = (uint8_t)value;
        value >>= 8;
    }
}

void ram_card_format(void)
{
    memset(&ram_card, 0, sizeof ram_card);
    uint8_t *b = ram_card.boot;
    b[0] = 0xeb;
    b[1] = 0x3c;
    b[2] = 0x90;
    memcpy(b + 3, "SUMITEST", 8);
    put(b + 11, 512, 2);
    b[13] = 1;
    put(b + 14, 1, 2);
    b[16] = 2;
    put(b + 17, RAM_ROOT * 16, 2);
    put(b + 19, SECTORS, 2);
    b[21] = 0xf8;
    put(b + 22, RAM_FAT, 2);
    put(b + 510, 0xaa55, 2);
    for (unsigned c = 0; c < 2; ++c) {
        uint8_t *fat = ram_card.fat[c];
        put(fat, 0xfff8, 2);
        put(fat + 2, 0xffff, 2);
        for (unsigned i = RAM_CLUSTERS + 2; i < 256; ++i)
            put(fat + 2 * i, BAD, 2);
    }
}

/* Where a sector lives, or NULL for one that only reads as bad marks. */
static uint8_t *sector(uint32_t lba, bool *bad)
{
    *bad = false;
    if (!lba)
        return ram_card.boot;
    if (lba < ROOT) {
        unsigned copy = (lba - COPY) / RAM_FAT, at = (lba - COPY) % RAM_FAT;
        *bad = at != 0;
        return at ? NULL : ram_card.fat[copy];
    }
    if (lba < DATA)
        return ram_card.root[lba - ROOT];
    if (lba - DATA < RAM_CLUSTERS)
        return ram_card.data[lba - DATA];
    return NULL;
}

bool blocks_lent(void)
{
    return false;
}

uint64_t blocks_start(void)
{
    return ram_card.removed ? 0 : SECTORS;
}

bool blocks_read(uint32_t lba, uint8_t bytes[SD_BYTES])
{
    if (ram_card.removed || lba >= SECTORS)
        return false;
    bool bad;
    const uint8_t *p = sector(lba, &bad);
    if (p)
        memcpy(bytes, p, SD_BYTES);
    else if (bad)
        for (unsigned i = 0; i < SD_BYTES; i += 2)
            put(bytes + i, BAD, 2);
    else
        memset(bytes, 0, SD_BYTES);
    return true;
}

bool blocks_write(uint32_t lba, const uint8_t bytes[SD_BYTES])
{
    if (ram_card.removed || !lba || lba >= SECTORS)
        return false;
    bool bad;
    uint8_t *p = sector(lba, &bad);
    if (!p)
        return false;
    memcpy(p, bytes, SD_BYTES);
    return true;
}

bool blocks_write_run(uint32_t lba, const uint8_t *bytes, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (!blocks_write(lba + i, bytes + i * SD_BYTES))
            return false;
    return true;
}

void blocks_stop(void) {}
