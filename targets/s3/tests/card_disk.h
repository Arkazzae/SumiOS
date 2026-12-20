#pragma once
#include <stdint.h>
#include <stdbool.h>

/* A two-sector directory and a fragmented file, generated on demand. */
typedef struct {
    const uint8_t *bytes;
    uint32_t size;
    bool wide, partition, duplicate, update, native;
} card_disk_t;
extern card_disk_t disk;
