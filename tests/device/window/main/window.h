#pragma once
#include <stddef.h>
#include <string.h>
#include "../app/app.h"

/* Identical bounds and CRC checks in the hardware and native MMU tests. */
static inline const char *window_header(const struct app_header *h)
{
    if (h->magic != APP_MAGIC)
        return "not an app";
    if (h->abi != APP_ABI)
        return "other interface version";
    if (h->base != APP_CODE)
        return "linked for another address";
    if (h->size < sizeof(*h) || h->size > APP_WINDOW)
        return "size";
    if (h->text_end <= APP_CODE + sizeof(*h) || h->text_end > APP_CODE + h->size)
        return "code size";
    if (h->entry < APP_CODE + sizeof(*h) || h->entry >= h->text_end)
        return "entry point outside the code";
    if (h->data_load < h->text_end - APP_CODE || h->data_load > h->size ||
        h->data_size != h->size - h->data_load)
        return "starting values of .data";
    if (h->data != APP_RAM || h->data_size > APP_RAM_SIZE ||
        h->bss_size > APP_RAM_SIZE - h->data_size)
        return "globals outside the RAM window";
    return NULL;
}

static uint32_t crc32(uint32_t crc, const uint8_t *p, uint32_t n)
{
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1));
    }
    return crc;
}

static inline const char *window_verify(const struct app_header *h, const uint8_t *p)
{
    enum { CRC_FIELD = offsetof(struct app_header, crc) };
    if (memcmp(p, h, sizeof *h))
        return "header in the data view differs from flash";
    static const uint8_t zero[4];
    uint32_t crc = crc32(~0u, p, CRC_FIELD);
    crc = crc32(crc, zero, 4);
    crc = ~crc32(crc, p + CRC_FIELD + 4, h->size - CRC_FIELD - 4);
    if (crc != h->crc)
        return "CRC";
    return NULL;
}

static inline void window_load(const struct app_header *h)
{
    memcpy((void *)APP_RAM, (const void *)(APP_CONST + h->data_load), h->data_size);
    memset((void *)(APP_RAM + h->data_size), 0, APP_RAM_SIZE - h->data_size);
}
