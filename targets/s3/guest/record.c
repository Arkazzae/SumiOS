#include "record.h"
#include <string.h>

static const char magic[] = "SUMIGST1"; /* Its first eight. */

static uint32_t crc(const guest_record_t *r)
{
    const uint8_t *p = (const uint8_t *)r;
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < offsetof(guest_record_t, check); ++i) {
        crc ^= p[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = crc >> 1 ^ (crc & 1 ? 0xedb88320u : 0);
    }
    return ~crc;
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
