#include "move.h"
#include <string.h>

bool guest_move_begin(guest_move_t *m, const ota_running_t *r, const ota_io_t *io)
{
    *m = (guest_move_t){.io = io, .closed = true};
    s3_sha256_begin(&m->hash);
    /* The header at 0xA000 has to be the one that the loader started from. */
    if (r->slot != OTA_B || r->state != OTA_STABLE || !io->read(OTA_META_B, &m->header, sizeof m->header) ||
        memcmp(&m->header.resident, &r->resident, sizeof r->resident) ||
        memcmp(m->header.version, r->version, sizeof r->version) ||
        m->header.size <= IMAGE_LIMIT || m->header.size > OTA_LIMIT || !io->erase(OTA_META_A))
        return false;
    uint32_t words[OTA_PAGE / 4];
    for (uint32_t at = 0; at < OTA_SECTOR; at += sizeof words) {
        if (!io->read(OTA_META_A + at, words, sizeof words))
            return false;
        for (unsigned i = 0; i < OTA_PAGE / 4; ++i)
            if (words[i] != UINT32_MAX)
                return false;
    }
    m->closed = false;
    return true;
}

int guest_move_step(guest_move_t *m)
{
    if (m->closed)
        return -1;
    m->closed = true; /* Every failure is the end. */
    const ota_io_t *io = m->io;
    uint32_t page[OTA_PAGE / 4], back[OTA_PAGE / 4];
    uint32_t stop = m->done + GUEST_MOVE_STEP < m->header.size ? m->done + GUEST_MOVE_STEP : m->header.size;
    if (!io->erase(OTA_A + m->done))
        return -1;
    while (m->done < stop) {
        uint32_t n = stop - m->done < OTA_PAGE ? stop - m->done : OTA_PAGE;
        if (!io->read(OTA_B + m->done, page, n) || !io->program(OTA_A + m->done, page, n) ||
            !io->read(OTA_A + m->done, back, n) || memcmp(page, back, n))
            return -1;
        s3_sha256_add(&m->hash, back, n);
        m->done += n;
    }
    if (m->done < m->header.size) {
        m->closed = false;
        return 1;
    }
    uint8_t digest[32];
    ota_header_t check;
    s3_sha256_end(&m->hash, digest);
    return !memcmp(digest, m->header.digest, sizeof digest) &&
           io->program(OTA_META_A, &m->header, sizeof m->header) &&
           io->read(OTA_META_A, &check, sizeof check) && !memcmp(&check, &m->header, sizeof check) ? 0 : -1;
}
