#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    RAM_DATA = 0x3fca0000, RAM_CODE = 0x40380000, ENTRY = RAM_CODE + 12,
    SEGMENT_LIMIT = 65536, IMAGE_LIMIT = 131072,
    PRIMARY = 0x20000, RESCUE = 0x2a0000,
};

typedef struct {
    uint32_t size;
    uint32_t digest[8];
} image_t;

/* The caller provides a 128 KiB staging/data window and 64 KiB of code RAM. */
typedef int (*read_fn)(uint32_t offset, uint32_t *buffer, int32_t bytes);
uint32_t choose_image(const image_t *primary, const image_t *rescue, read_fn read_flash,
                      uint32_t *data, uint32_t *code);
bool sha256_matches(const uint8_t *input, uint32_t size, const uint32_t expected[8]);
