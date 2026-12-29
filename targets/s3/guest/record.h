#pragma once
/* What flash says of the guest: one sector at 0xF000, before the settings.
 *
 * 0x000  the record, one page, programmed last
 * 0x100  a word that ends it: the guest is being removed
 * 0x400  the partition table as it was before the guest, 3 KB */
#include "image.h"

enum {
    GUEST_RECORD = 0xf000, GUEST_ENDED = GUEST_RECORD + 256, GUEST_SAVED = GUEST_RECORD + 1024,
    GUEST_TABLE = 0x8000, GUEST_TABLE_BYTES = 0xc00,
    /* System B, the gap behind it, and the pages that the library may give up. */
    GUEST_AT = 0x2c0000,
    GUEST_LIBRARY = 0x530000, GUEST_LIBRARY_PAGES = 45,
    GUEST_APPS_LEFT = 8,             /* Pages for apps that stay, and the shelf. */
    GUEST_END = 0x800000 - (GUEST_APPS_LEFT + 1) * GUEST_PAGE,
    GUEST_SECTOR = 4096, GUEST_FLASH_PAGE = 256,
    GUEST_NAME = 64,
};
_Static_assert(GUEST_LIBRARY + GUEST_LIBRARY_PAGES * GUEST_PAGE == 0x800000, "the library's pages end with the flash");

typedef struct {
    char magic[8];           /* "SUMIGST1" */
    uint32_t at, size;       /* Of the image in flash. */
    uint32_t end;            /* Behind the last byte of the guest and its data. */
    uint32_t zero;
    uint8_t digest[GUEST_DIGEST]; /* The one that ends the image. */
    char name[GUEST_NAME];   /* The file's. Ended. */
    uint8_t reserved[132];
    uint32_t check;          /* CRC-32 of all before it. */
} guest_record_t;
_Static_assert(sizeof(guest_record_t) == GUEST_FLASH_PAGE, "a record is one page");

void guest_record_seal(guest_record_t *record);
/* Of a page read from flash: it is whole, and what it says of places is
 * within what a guest may have. */
bool guest_record_sound(const guest_record_t *record);
/* The library's pages under the guest, from the first one. */
static inline unsigned guest_pages(const guest_record_t *record)
{
    return record->end <= GUEST_LIBRARY ? 0 : (record->end - GUEST_LIBRARY + GUEST_PAGE - 1) / GUEST_PAGE;
}
