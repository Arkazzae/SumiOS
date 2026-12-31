#include "slots.h"
#include "screen.h"
#include "pick.h"
#include <string.h>

typedef struct {
    ota_header_t header;
    uint32_t slot, state;
} candidate_t;

static bool candidate(candidate_t *c, uint32_t slot, const ota_io_t *io, const ota_running_t *r)
{
    uint32_t at = ota_meta(slot), tried, accepted;
    if (!io->read(at, &c->header, sizeof c->header) ||
        !io->read(at + OTA_TRIED, &tried, 4) || !io->read(at + OTA_ACCEPTED, &accepted, 4))
        return false;
    /* After even a cold power loss, never retry a consumed trial. */
    if (tried == UINT32_MAX && accepted == UINT32_MAX)
        c->state = OTA_TRIAL;
    else if (tried == OTA_MARK && accepted == OTA_MARK)
        c->state = OTA_STABLE;
    else
        return false;
    c->slot = slot;
    return ota_authorize(&c->header, r);
}

/* Check the entire file, including the unmapped alignment gap. The next
 * stage independently checks the exact resident and mapped bytes it uses. */
static bool intact(const candidate_t *c, read_fn read_flash, uint32_t *scratch)
{
    s3_sha256_t hash;
    s3_sha256_begin(&hash);
    for (unsigned pos = 0; pos < c->header.size;) {
        unsigned n = c->header.size - pos;
        if (n > 4096)
            n = 4096;
        if (read_flash(c->slot + pos, scratch, n))
            return false;
        if (!pos && (scratch[7] < 44 || memcmp(scratch + 8, "S3MAP001", 8) ||
                     scratch[10] != c->header.size - IMAGE_LIMIT))
            return false;
        s3_sha256_add(&hash, scratch, n);
        pos += n;
#ifdef S3_BOOT_SCREEN
        loader_screen_set(S3_BOOT_HEADERS + (S3_BOOT_FILE - S3_BOOT_HEADERS) * pos / c->header.size);
#endif
    }
    uint8_t digest[32];
    s3_sha256_end(&hash, digest);
    return !memcmp(digest, c->header.digest, sizeof digest);
}

bool s3_load_slot(ota_running_t *r, const ota_io_t *io, read_fn read_flash,
                  map_fn map, uint32_t *data, uint32_t *code,
                  const volatile s3_trial_t *last, uint32_t cause)
{
    candidate_t a, b;
    candidate_t *first = candidate(&a, OTA_A, io, r) ? &a : NULL;
    candidate_t *second = candidate(&b, OTA_B, io, r) ? &b : NULL;
#ifdef S3_BOOT_SCREEN
    loader_screen_set(S3_BOOT_HEADERS);
#endif
    if (second && (!first || ota_newer(second->header.version, first->header.version))) {
        candidate_t *temp = first;
        first = second;
        second = temp;
    }
    for (candidate_t *c = first; c; c = c == first ? second : NULL) {
        const image_t *image = &c->header.resident;
        if ((last->slot == c->slot && s3_unconfirmed(last, cause, image)) ||
            !intact(c, read_flash, data))
            continue;
        if (c->state == OTA_TRIAL && !ota_mark(io, ota_meta(c->slot) + OTA_TRIED))
            continue;
#ifdef S3_BOOT_PICKER
        loader_trial = c->state == OTA_TRIAL;
#endif
        if (!s3_load_image(image, c->slot, read_flash, map, data, code))
            continue;
        r->slot = c->slot;
        r->state = c->state;
        r->resident = *image;
        memcpy(r->version, c->header.version, sizeof r->version);
        return true;
    }
    return false;
}
