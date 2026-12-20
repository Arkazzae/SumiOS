#include "read.h"
#include <string.h>

void card_begin(card_reader_t *r, uint32_t now, const image_t *image, uint8_t *buffer)
{
    *r = (card_reader_t){.image = image};
    fat_begin(&r->fat, 0, buffer, image->size);
    sd_start(&r->sd, now);
}

static bool consume(void *context, const uint8_t *bytes, unsigned size)
{
    return s3_update_feed(context, bytes, size) == UPDATE_OK;
}

void card_update_begin(card_reader_t *r, uint32_t now, s3_update_t *update)
{
    *r = (card_reader_t){.update = update};
    s3_update_begin(update);
    fat_stream(&r->fat, 0, "SUMIOS  UPD",
               UPDATE_HEADER + UPDATE_TEXT_MAX + UPDATE_SIGNATURE + S3_RELEASE_SLOT,
               consume, update);
    sd_start(&r->sd, now);
}

static bool native(void *context, const uint8_t *bytes, unsigned size)
{
    return ota_feed(context, bytes, size);
}

void card_native_begin(card_reader_t *r, uint32_t now, ota_stream_t *stream)
{
    *r = (card_reader_t){.ota = stream};
    fat_stream(&r->fat, 0, "SUMIOS  S3U", OTA_PAGE + OTA_LIMIT, native, stream);
    sd_start(&r->sd, now);
}

enum card_status card_step(card_reader_t *r, uint32_t now)
{
    fat_t *f = &r->fat;
    if (!f->sectors) {
        enum sd_result result = sd_init(&r->sd, now);
        if (result == SD_ERROR)
            return CARD_UNAVAILABLE;
        if (result == SD_READY)
            f->sectors = r->sd.sectors;
        return CARD_BUSY;
    }
    enum sd_result result = sd_read(&r->sd, now, f->lba, r->sector);
    if (result == SD_ERROR)
        return CARD_UNAVAILABLE;
    if (result == SD_WAIT)
        return CARD_BUSY;
    switch (fat_feed(f, r->sector)) {
    case FAT_INVALID: return CARD_FORMAT;
    case FAT_REJECTED: return CARD_REJECTED;
    case FAT_EMPTY:
        if (r->ota)
            return CARD_NO_NATIVE;
        if (r->update)
            return CARD_NO_UPDATE;
        return r->mismatch ? CARD_CHANGED : CARD_MISSING;
    case FAT_MATCH:
        if (r->ota) {
            if (!ota_finish(r->ota))
                return CARD_REJECTED;
            return r->ota->io ? CARD_STAGED : CARD_APPROVE;
        }
        if (r->update)
            return s3_update_end(r->update) == UPDATE_OK ? CARD_SIGNED : CARD_REJECTED;
        if (sha256_matches(f->out, f->size, r->image->digest))
            return CARD_VERIFIED;
        r->mismatch = true;
        fat_more(f);
        break;
    case FAT_READ: break;
    }
    return CARD_BUSY;
}

void card_stop(card_reader_t *r)
{
    sd_stop(&r->sd);
    if (r->fat.out)
        memset(r->fat.out, 0, r->fat.size);
    if (r->update)
        memset(r->update, 0, sizeof *r->update);
    if (r->ota)
        memset(r->ota, 0, sizeof *r->ota);
    *r = (card_reader_t){0};
}
