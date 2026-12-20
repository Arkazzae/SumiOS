#pragma once
#include "sd.h"
#include "fat.h"
#include "../boot/loader/image.h"
#include "../update/verify.h"
#include "../update/ota.h"

enum card_status {
    CARD_CLOSED, CARD_CHOOSE, CARD_BUSY, CARD_UNAVAILABLE, CARD_FORMAT, CARD_MISSING,
    CARD_CHANGED, CARD_STORAGE, CARD_VERIFIED, CARD_NO_UPDATE, CARD_REJECTED, CARD_SIGNED,
    CARD_NO_NATIVE, CARD_APPROVE, CARD_STAGED, CARD_POWER
};

typedef struct {
    sd_t sd;
    fat_t fat;
    const image_t *image;
    s3_update_t *update;
    ota_stream_t *ota;
    bool mismatch;
    uint8_t sector[SD_BYTES];
} card_reader_t;

/* The caller owns a buffer of image->size bytes until stop. No flash
 * access is needed to read the file or to reject a wrong digest. */
void card_begin(card_reader_t *r, uint32_t now, const image_t *image, uint8_t *buffer);
void card_update_begin(card_reader_t *r, uint32_t now, s3_update_t *update);
void card_native_begin(card_reader_t *r, uint32_t now, ota_stream_t *stream);
enum card_status card_step(card_reader_t *r, uint32_t now);
void card_stop(card_reader_t *r);
