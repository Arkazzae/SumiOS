/* The card of the apps test: the first sectors of a FAT16 card, made by
 * fixture.py and kept in flash after the rescue image. The rest of the
 * card reads as zeros. Writes are refused. Only for emulator disks. */
#include "tests/card_model.h"
#include "boot/mapper.h"
#include "card.h"
#include "fixture.h"
#include <string.h>

enum { SECTORS = 16384, ENTRY = 128 };
#define BYTES ((const uint8_t *)(0x3c000000 + ENTRY * 65536))

void card_map(void)
{
    map_flash_pages(ENTRY, CARD_AT, CARD_PAGES);
}

bool model_sector(uint32_t lba, uint8_t out[512])
{
    if (lba >= SECTORS)
        return false;
    if (lba < CARD_SECTORS)
        memcpy(out, BYTES + lba * 512, 512);
    else
        memset(out, 0, 512);
    return true;
}
