/* What the large test package keeps in its memory, for the package and for the
 * session that opens it (targets/s3/boot/arena_session.c). */
#pragma once
#include <stdint.h>

enum {
    LARGE_BLOCK = 160 * 1024 / 4, LARGE_STATE = 1000, /* Words. */
    LARGE_BAR = 7, LARGE_LEFT = 8, LARGE_ROW = 60, /* Bit 0 is the bar on the left. */
};

static inline uint32_t large_word(uint32_t i)
{
    i = (i + 1) * 2654435761u;
    return i ^ i >> 15;
}

static inline uint32_t large_add(uint32_t sum, uint32_t word)
{
    return (sum ^ word) * 16777619u;
}

/* The checksum after `keys` presses, when all of it was zero at the start and
 * nobody else has written to it since. */
static inline uint32_t large_sum(uint32_t keys)
{
    uint32_t sum = large_add(2166136261u, keys);
    for (uint32_t i = 0; i < LARGE_BLOCK + LARGE_STATE; ++i)
        sum = large_add(sum, large_word(i));
    return large_add(sum, 0);
}
