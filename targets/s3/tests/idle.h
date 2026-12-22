/* Memory whose owner does not use it just now, for the host tests
 * (S3_IDLE_TEST). It is left as another user might leave it, filled with
 * 0xA5, and under AddressSanitizer any access stops the test. Without
 * the sanitizer only a write is seen, when the owner wakes. */
#pragma once
#include <sanitizer/asan_interface.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline void s3_idle(void *at, size_t size)
{
    ASAN_UNPOISON_MEMORY_REGION(at, size);
    memset(at, 0xa5, size);
    ASAN_POISON_MEMORY_REGION(at, size);
}

/* Before memory with secrets goes back: the fill would hide a missing wipe. */
static inline void s3_wiped(const void *at, size_t size)
{
    for (size_t i = 0; i < size; ++i)
        if (((const uint8_t *)at)[i]) {
            fprintf(stderr, "memory given back unwiped at byte %zu of %zu\n", i, size);
            abort();
        }
}

static inline void s3_busy(void *at, size_t size)
{
    ASAN_UNPOISON_MEMORY_REGION(at, size);
    for (size_t i = 0; i < size; ++i)
        if (((const uint8_t *)at)[i] != 0xa5) {
            fprintf(stderr, "idle memory written at byte %zu of %zu\n", i, size);
            abort();
        }
}
