/* What the large test package keeps in its memory, for the package and for the
 * session that opens it (targets/s3/boot/arena_session.c). */
#pragma once
#include <stdint.h>

enum {
    LARGE_BLOCK = 160 * 1024 / 4, LARGE_STATE = 1000, /* Words. */
    SMALL_STATE = 9000, /* Of its other table, which has no block. */
    LARGE_HEAD = 3,     /* Before the pattern in the state of both. */
    FLASH_KEYS = 1000,  /* What a piece in flash that holds counts for. */
    KEPT_KEYS = 500,    /* What a table that gets all from the other one begins with. */
    KEPT_WORDS = 300,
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

/* The checksum of a table with `words` of pattern after `keys` presses, when
 * all of it was zero at the start and nobody else has written to it since.
 * `became` is what os_became() gives it. */
static inline uint32_t pattern_sum(uint32_t words, uint32_t keys, uint32_t became)
{
    uint32_t sum = large_add(2166136261u, keys);
    for (uint32_t i = 0; i < words; ++i)
        sum = large_add(sum, large_word(i));
    return large_add(large_add(sum, 0), became);
}

static inline uint32_t large_sum(uint32_t keys, uint32_t became)
{
    return pattern_sum(LARGE_BLOCK + LARGE_STATE, keys, became);
}

static inline uint32_t small_sum(uint32_t keys, uint32_t became)
{
    return pattern_sum(SMALL_STATE, keys, became);
}
