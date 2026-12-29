#include "record.h"
#include <string.h>

static const char magic[] = "SUMIGST1"; /* Its first eight. */

uint32_t guest_crc(uint32_t crc, const void *data, uint32_t size)
{
    const uint8_t *p = data;
    crc = ~crc;
    while (size--) {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return ~crc;
}

static uint32_t crc(const guest_record_t *r)
{
    return guest_crc(0, r, offsetof(guest_record_t, check));
}

void guest_record_seal(guest_record_t *r)
{
    memcpy(r->magic, magic, sizeof r->magic);
    r->check = crc(r);
}

bool guest_record_sound(const guest_record_t *r)
{
    return !memcmp(r->magic, magic, sizeof r->magic) && r->check == crc(r) && r->at == GUEST_AT &&
           r->end <= GUEST_END && r->end >= r->at && !(r->end % GUEST_SECTOR) &&
           r->size >= GUEST_HEAD + GUEST_DIGEST && r->size <= r->end - r->at &&
           !r->name[GUEST_NAME - 1];
}
