#pragma once
#include "sd.h"
#include "fat.h"
#include "../update/verify.h"
#include "../update/ota.h"

enum card_status {
    CARD_CLOSED, CARD_CHOOSE, CARD_BUSY, CARD_UNAVAILABLE, CARD_FORMAT, CARD_STORAGE,
    CARD_NO_UPDATE, CARD_REJECTED, CARD_SIGNED,
    CARD_NO_NATIVE, CARD_APPROVE, CARD_STAGED, CARD_POWER
};

typedef struct {
    sd_t sd;
    fat_t fat;
    s3_update_t *update;
    ota_stream_t *ota;
    uint8_t sector[SD_BYTES];
} card_reader_t;

void card_update_begin(card_reader_t *r, uint32_t now, s3_update_t *update);
void card_native_begin(card_reader_t *r, uint32_t now, ota_stream_t *stream);
enum card_status card_step(card_reader_t *r, uint32_t now);
void card_stop(card_reader_t *r);
