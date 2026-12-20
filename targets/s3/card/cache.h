#pragma once
#include "../boot/loader/image.h"
#include "../boot/catalog/scan.h"
#include "../app.h"
#include "package.h"

enum { CACHE_TAG = 44, CACHE_BASE = S3_END - S3_APP_COUNT * OS_APP_PAGE };
_Static_assert((unsigned)CACHE_BASE >= S3_APPS, "cache outside app partition");

static inline uint32_t cache_address(unsigned index)
{
    /* Level and QR were the first two slots, at 0x7f0000 and 0x7e0000. */
    unsigned page = index == S3_APP_QR ? 2 : index == S3_APP_LEVEL ? 1 : index + 1;
    return S3_END - page * OS_APP_PAGE;
}

/* The board implementation confines access to the reserved pages. */
bool cache_read(uint32_t address, void *out, unsigned size);
bool cache_program(uint32_t address, const void *bytes, unsigned size);
bool cache_store(unsigned index, const image_t *image, const uint8_t *bytes);
