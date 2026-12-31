#include "image.h"
#include "pick.h"
#ifdef S3_BOOT_PICKER
#include <string.h>
enum { MAP_WORDS = 11, PICK_WORD = MAP_WORDS + 2 };
#endif

/* Only the two-segment, little-endian ROM images produced for this target.
 * The jump target and the code's place are fixed. The data's place is the one
 * address taken from flash: read after the whole file passed its hash, held to
 * the memory between the code and the staging area, and used as a distance
 * below that area. An update may change the size of the code, and the loader
 * stays the same. */
bool s3_load_image(const image_t *image, uint32_t slot, read_fn read_flash, map_fn map,
                   uint32_t *data, uint32_t *code)
{
    uint32_t size = image->size;
    if (size < 96 || size > IMAGE_LIMIT || size % 16)
        return false;
    for (uint32_t pos = 0; pos < size;) {
        uint32_t count = size - pos;
        if (count > 1024)
            count = 1024;
        if (read_flash(slot + pos, data + pos / 4, count))
            return false;
        pos += count;
    }

    /* Hash exactly the bytes to be unpacked, including headers and trailer. */
    const uint8_t *raw = (const uint8_t *)data;
    if (!sha256_matches(raw, size, image->digest) || raw[0] != 0xe9 || raw[1] != 2 ||
        data[1] != ENTRY || raw[12] != 9 || raw[13] != 0 || raw[23] != 1)
        return false;
    uint32_t at = data[6], dlen = data[7];
    if (!dlen || dlen % 4 || dlen > SEGMENT_LIMIT || 40 + dlen + 16 + 32 > size)
        return false;
    const uint32_t *text = data + 10 + dlen / 4;
    uint32_t ilen = text[-1];
    if (text[-2] != RAM_CODE || ilen < 16 || ilen % 4 || ilen > SEGMENT_LIMIT ||
        ((40 + dlen + ilen + 16) & ~15u) + 32 != size)
        return false;

    /* Not over the code, which is in place before the data moves, and not above
     * the staging area, so that a forward copy moves it. 64 keeps the guard of
     * the stack aligned for a data segment of any length. */
    if (at % 64 || at < RAM_ALIAS + ((ilen + 15) & ~15u) || at > RAM_DATA)
        return false;

    /* start.S literals. Both the BSS clear and downward stack must stay in DRAM. */
    uint32_t top = text[0], begin = text[1], end = text[2];
    if (begin != at + ((dlen + 15) & ~15u) || end <= begin || end % 16 ||
        end > STACK_LIMIT - 64 - 12288 || top != end + 64 + 12288)
        return false;

#ifdef S3_BOOT_PICKER
    bool picker = false;
#endif
    /* "S3MAP001" at the head of the authenticated data segment. Offset
     * within a slot and virtual base stay fixed when the active slot changes. */
    if (dlen >= 8 && data[8] == 0x414d3353 && data[9] == 0x31303050) {
        if (!map || dlen < 44)
            return false;
        uint32_t length = data[10];
        if (!length || length > MAPPED_LIMIT || length % 16)
            return false;
#ifdef S3_BOOT_PICKER
        /* The resident digest already covers the tag and its empty word.
         * Start listening while the mapped payload is still being checked. */
        const uint32_t *resident = data + 8;
        picker = dlen >= 4 * (PICK_WORD + 1) && !memcmp(resident + MAP_WORDS, "S3PICK01", 8) &&
                 !resident[PICK_WORD];
        if (picker)
            loader_menu_hint(slot);
#endif
        const uint8_t *mapped = map(slot + IMAGE_LIMIT, length);
        if (!mapped || !sha256_matches(mapped, length, data + 11))
            return false;
    }

    for (uint32_t i = 0; i < ilen / 4; ++i)
        code[i] = text[i];
    /* The data segment moves down, over the header at least, so copy forwards. */
    uint32_t *to = data - (RAM_DATA - at) / 4;
    for (uint32_t i = 0; i < dlen / 4; ++i)
        to[i] = data[i + 8];
#ifdef S3_BOOT_PICKER
    if (picker)
        to[PICK_WORD] = loader_menu_pick();
#endif
    return true;
}

uint32_t choose_image(const image_t *primary, const image_t *rescue, read_fn read_flash, map_fn map,
                      uint32_t *data, uint32_t *code)
{
    if (primary && s3_load_image(primary, PRIMARY, read_flash, map, data, code))
        return PRIMARY;
    if (s3_load_image(rescue, RESCUE, read_flash, NULL, data, code))
        return RESCUE;
    return 0;
}
