#include "image.h"

/* Only the two-segment, little-endian ROM images produced for this target.
 * No flash-supplied address is ever used as a destination or jump target. */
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
        data[1] != ENTRY || raw[12] != 9 || raw[13] != 0 || raw[23] != 1 || data[6] != RAM_DATA)
        return false;
    uint32_t dlen = data[7];
    if (!dlen || dlen % 4 || dlen > SEGMENT_LIMIT || 40 + dlen + 16 + 32 > size)
        return false;
    const uint32_t *text = data + 10 + dlen / 4;
    uint32_t ilen = text[-1];
    if (text[-2] != RAM_CODE || ilen < 16 || ilen % 4 || ilen > SEGMENT_LIMIT ||
        ((40 + dlen + ilen + 16) & ~15u) + 32 != size)
        return false;

    /* start.S literals. Both the BSS clear and downward stack must stay in DRAM. */
    uint32_t top = text[0], begin = text[1], end = text[2];
    if (begin != RAM_DATA + ((dlen + 15) & ~15u) || end <= begin || end % 16 ||
        end > RAM_DATA + DATA_LIMIT - 64 - 12288 || top != end + 64 + 12288)
        return false;

    /* "S3MAP001" at the head of the authenticated data segment. Offset
     * within a slot and virtual base stay fixed when the active slot changes. */
    if (dlen >= 8 && data[8] == 0x414d3353 && data[9] == 0x31303050) {
        if (!map || dlen < 44)
            return false;
        uint32_t length = data[10];
        if (!length || length > MAPPED_LIMIT || length % 16)
            return false;
        const uint8_t *mapped = map(slot + IMAGE_LIMIT, length);
        if (!mapped || !sha256_matches(mapped, length, data + 11))
            return false;
    }

    for (uint32_t i = 0; i < ilen / 4; ++i)
        code[i] = text[i];
    /* The data segment moves down over the header, so copy forwards. */
    for (uint32_t i = 0; i < dlen / 4; ++i)
        data[i] = data[i + 8];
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
