#pragma once

#include "../../../targets/s3/boot/loader/sha256.h"
#include "../layout.h"

typedef enum {
    DL_IDLE,
    DL_CHECK,
    DL_FETCH,
    DL_READY,
    DL_CARD,
    DL_SPACE,
    DL_OFFLINE,
    DL_DENIED,
    DL_NETWORK,
    DL_INVALID
} dl_state_t;

typedef struct {
    dl_state_t state;
    unsigned choice, file, pos, part_end;
    bool request;
    os_file_t *handle;
    s3_sha256_t sha;
    uint8_t buffer[16 * 1024];
} download_t;

static inline bool downloading(const download_t *d)
{
    return d->state == DL_CHECK || d->state == DL_FETCH;
}

unsigned dl_missing(unsigned choice);
const char *dl_name(const download_t *d);
unsigned dl_size(const download_t *d);
void dl_start(download_t *d, unsigned choice);
void dl_step(download_t *d);
void dl_stop(download_t *d);
