/* The format is esp_app_format.h of ESP-IDF, the rules are those of its
 * second stage (esp_image_format.c, bootloader_utility.c), and stricter:
 * that one writes wherever an image says. */
#include "image.h"

enum { MAGIC = 0xe9, CHIP_ESP32S3 = 9 };

guest_error_t guest_image_head(guest_image_t *image, const uint8_t head[GUEST_HEAD], uint32_t limit)
{
    *image = (guest_image_t){.entry = guest_word(head + 4), .limit = limit, .at = GUEST_HEAD, .total = head[1]};
    if (head[0] != MAGIC || !image->total || image->total > GUEST_SEGMENTS)
        return GUEST_NOT_FIRMWARE;
    if (head[12] != CHIP_ESP32S3 || head[13])
        return GUEST_OTHER_CHIP;
    /* The lowest revision it runs on, as major * 100 + minor. Every
     * ESP32-S3 is a revision 0. An erased field means any. */
    unsigned revision = head[15] | head[16] << 8;
    if (revision >= 100 && revision != 0xffff)
        return GUEST_OTHER_CHIP;
    /* Without the digest nothing but one byte would guard the image. */
    if (head[23] != 1)
        return GUEST_UNSUPPORTED;
    return GUEST_OK;
}

/* Whether [at, at + bytes) lies in [from, end). */
static bool inside(uint32_t at, uint32_t bytes, uint32_t from, uint32_t end)
{
    return at >= from && at <= end && bytes <= end - at;
}

static bool place(guest_segment_t *s)
{
    if (s->to < 0x10000000) /* ESP-IDF's padding between segments. */
        s->kind = GUEST_SKIP;
    else if (inside(s->to, s->bytes, GUEST_CONSTANTS, GUEST_CONSTANTS_END))
        s->kind = GUEST_MAP_CONSTANTS;
    else if (inside(s->to, s->bytes, GUEST_TEXT, GUEST_TEXT_END))
        s->kind = GUEST_MAP_TEXT;
    else if (inside(s->to, s->bytes, GUEST_RAM, GUEST_RAM_END) || inside(s->to, s->bytes, GUEST_CODE, GUEST_CODE_END))
        s->kind = GUEST_TO_RAM;
    else if (inside(s->to, s->bytes, GUEST_RTC_FAST, GUEST_RTC_FAST_END) ||
             inside(s->to, s->bytes, GUEST_RTC_SLOW, GUEST_RTC_SLOW_END))
        s->kind = GUEST_TO_RTC;
    else
        return false;
    return true;
}

/* Code and data share the memory from 0x3fc88000 on, under two addresses.
 * Below that code has memory of its own, which stays apart here. */
static uint32_t memory(uint32_t at)
{
    return at >= GUEST_CODE && at < GUEST_CODE_END ? at - GUEST_BUS : at;
}

guest_error_t guest_image_segment(guest_image_t *image, const uint8_t head[GUEST_SEGMENT_HEAD])
{
    if (image->count >= image->total || image->at > image->limit ||
        image->limit - image->at < GUEST_SEGMENT_HEAD)
        return GUEST_DAMAGED;
    guest_segment_t s = {.to = guest_word(head), .bytes = guest_word(head + 4), .from = image->at + GUEST_SEGMENT_HEAD};
    if (s.bytes % 4 || s.bytes > image->limit - s.from)
        return GUEST_DAMAGED;
    if (!place(&s) || (s.kind != GUEST_SKIP && s.to % 4))
        return GUEST_UNSUPPORTED;
    bool mapped = s.kind == GUEST_MAP_CONSTANTS || s.kind == GUEST_MAP_TEXT;
    /* A page of flash shows as a page of memory. */
    if (mapped && (!s.bytes || (s.to - s.from) % GUEST_PAGE))
        return GUEST_UNSUPPORTED;
    for (unsigned i = 0; i < image->count; ++i) {
        const guest_segment_t *o = &image->segment[i];
        if (s.kind == GUEST_SKIP || o->kind == GUEST_SKIP)
            continue;
        if (mapped && o->kind == s.kind) /* The second stage maps one of each. */
            return GUEST_UNSUPPORTED;
        uint32_t a = memory(s.to), b = memory(o->to);
        if (a < b + o->bytes && b < a + s.bytes)
            return GUEST_UNSUPPORTED;
    }
    image->segment[image->count++] = s;
    image->at = s.from + s.bytes;
    return GUEST_OK;
}

bool guest_image_mapped(const guest_image_t *image)
{
    for (unsigned i = 0; i < image->count; ++i)
        if (image->segment[i].kind == GUEST_MAP_CONSTANTS || image->segment[i].kind == GUEST_MAP_TEXT)
            return true;
    return false;
}

guest_error_t guest_image_end(guest_image_t *image)
{
    if (image->count != image->total)
        return GUEST_DAMAGED;
    /* The checksum is the last byte of a block of 16. */
    uint32_t body = (image->at | 15) + 1;
    if (body > image->limit || image->limit - body < GUEST_DIGEST)
        return GUEST_DAMAGED;
    const guest_segment_t *constants = NULL, *text = NULL, *entry = NULL;
    for (unsigned i = 0; i < image->count; ++i) {
        const guest_segment_t *s = &image->segment[i];
        if (s->kind == GUEST_MAP_CONSTANTS)
            constants = s;
        if (s->kind == GUEST_MAP_TEXT)
            text = s;
        if (s->kind == GUEST_TO_RAM && s->to >= GUEST_CODE && image->entry >= s->to &&
            image->entry - s->to < s->bytes)
            entry = s;
    }
    if (!entry)
        return GUEST_UNSUPPORTED;
    /* Both windows show the same 512 pages, so they need different ones. */
    if (constants && text) {
        uint32_t a = (constants->to - GUEST_CONSTANTS) / GUEST_PAGE, b = (text->to - GUEST_TEXT) / GUEST_PAGE;
        uint32_t c = (constants->to - GUEST_CONSTANTS + constants->bytes - 1) / GUEST_PAGE;
        uint32_t d = (text->to - GUEST_TEXT + text->bytes - 1) / GUEST_PAGE;
        if (a <= d && b <= c)
            return GUEST_UNSUPPORTED;
    }
    image->size = body + GUEST_DIGEST;
    return GUEST_OK;
}
