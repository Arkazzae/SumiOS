#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

enum {
    RAM_DATA = 0x3fca0000, RAM_CODE = 0x40380000, ENTRY = RAM_CODE + 12,
    SEGMENT_LIMIT = 65536, IMAGE_LIMIT = 131072,
    RAM_ALIAS = RAM_CODE - 0x6f0000, /* RAM_CODE on the data bus. */
    STACK_LIMIT = 0x3fce7000,        /* ROM and ABI storage follow. */
    PRIMARY = 0x20000, RESCUE = 0x2a0000,
    MAPPED_LIMIT = RESCUE - PRIMARY - IMAGE_LIMIT,
    MAPPED_PAGE = 16, MAPPED_BASE = 0x3c000000 + MAPPED_PAGE * 65536,
};

typedef struct {
    uint32_t size;
    uint32_t digest[8];
} image_t;

/* data is the staging area, the 128 KiB at RAM_DATA. The image's data segment
 * ends up there or up to 64 KiB lower, behind its code, so that much before
 * data must be writable. code is where RAM_CODE lies. BSS and stack can extend
 * to STACK_LIMIT. */
typedef int (*read_fn)(uint32_t offset, uint32_t *buffer, int32_t bytes);
typedef const uint8_t *(*map_fn)(uint32_t offset, uint32_t size);
bool s3_load_image(const image_t *image, uint32_t slot, read_fn read_flash, map_fn map,
                   uint32_t *data, uint32_t *code);
/* A null primary skips a failed trial. The rescue runs entirely in RAM. */
uint32_t choose_image(const image_t *primary, const image_t *rescue, read_fn read_flash, map_fn map,
                      uint32_t *data, uint32_t *code);
bool sha256_matches(const uint8_t *input, uint32_t size, const uint32_t expected[8]);
