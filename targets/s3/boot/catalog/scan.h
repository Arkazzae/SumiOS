#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

enum { S3_APPS = 0x530000, S3_END = 0x800000 };

typedef struct {
    const char *id;
    uint32_t offset;
} s3_entry_t;

/* Borrow 4096 aligned bytes. Only unique CRC-checked matches have nonzero
 * offsets after this pass. Execution requires a separate SHA check.
 * Do not install on a read fault or an ambiguous catalog. */
bool s3_scan(void *scratch, void (*send)(const char *), s3_entry_t *targets, size_t count);
