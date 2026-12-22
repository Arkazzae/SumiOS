#include "read.h"
#include "blocks.h"
#include <string.h>

static bool consume(void *context, const uint8_t *bytes, unsigned size)
{
    return s3_update_feed(context, bytes, size) == UPDATE_OK;
}

/* A lent card is left alone. The first step then ends as without a card. */
static void start(card_reader_t *r, uint32_t now)
{
    if (blocks_reserve(true))
        sd_start(&r->sd, now);
}

void card_update_begin(card_reader_t *r, uint32_t now, s3_update_t *update)
{
    *r = (card_reader_t){.update = update};
    s3_update_begin(update);
    fat_stream(&r->fat, 0, "SUMIOS  UPD",
               UPDATE_HEADER + UPDATE_TEXT_MAX + UPDATE_SIGNATURE + S3_RELEASE_SLOT,
               consume, update);
    start(r, now);
}

static bool native(void *context, const uint8_t *bytes, unsigned size)
{
    return ota_feed(context, bytes, size);
}

void card_native_begin(card_reader_t *r, uint32_t now, ota_stream_t *stream)
{
    *r = (card_reader_t){.ota = stream};
    fat_stream(&r->fat, 0, "SUMIOS  S3U", OTA_PAGE + OTA_LIMIT, native, stream);
    start(r, now);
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
        return r->ota ? CARD_NO_NATIVE : CARD_NO_UPDATE;
    case FAT_MATCH:
        if (r->ota) {
            if (!ota_finish(r->ota))
                return CARD_REJECTED;
            return r->ota->io ? CARD_STAGED : CARD_APPROVE;
        }
        return s3_update_end(r->update) == UPDATE_OK ? CARD_SIGNED : CARD_REJECTED;
    case FAT_READ: break;
    }
    return CARD_BUSY;
}

void card_stop(card_reader_t *r)
{
    sd_stop(&r->sd);
    blocks_reserve(false);
    if (r->update)
        memset(r->update, 0, sizeof *r->update);
    if (r->ota)
        memset(r->ota, 0, sizeof *r->ota);
    *r = (card_reader_t){0};
}
