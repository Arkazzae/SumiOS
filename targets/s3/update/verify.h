#pragma once
#include "update/update.h"
#include "../boot/loader/sha256.h"

enum { S3_RELEASE_SLOT = 0x280000 };
#define S3_RELEASE_BOARD "cardputer-adv"

/* A card update file can be much larger than RAM. Only its description,
 * signature and first image bytes have to survive between sector reads. */
typedef struct {
    s3_sha256_t hash;
    update_io_t io;
    update_file_t file;
    bool closed;
} s3_update_t;

void s3_update_begin(s3_update_t *s);
update_error_t s3_update_feed(s3_update_t *s, const void *bytes, size_t count);
update_error_t s3_update_end(s3_update_t *s);
