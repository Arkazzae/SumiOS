/* The constants of both fixture packages: word i is WORD(i). The probe
 * computes the same values to check what the app read from each page. */
#pragma once
#include <stdint.h>

#define WORD(i) ((uint32_t)(i) * 2654435761u ^ 0x5bd1e995u)
#define T1(i) WORD(i),
#define T16(i) T1((i) * 16 + 0) T1((i) * 16 + 1) T1((i) * 16 + 2) T1((i) * 16 + 3) \
    T1((i) * 16 + 4) T1((i) * 16 + 5) T1((i) * 16 + 6) T1((i) * 16 + 7) T1((i) * 16 + 8) \
    T1((i) * 16 + 9) T1((i) * 16 + 10) T1((i) * 16 + 11) T1((i) * 16 + 12) T1((i) * 16 + 13) \
    T1((i) * 16 + 14) T1((i) * 16 + 15)
#define T256(i) T16((i) * 16 + 0) T16((i) * 16 + 1) T16((i) * 16 + 2) T16((i) * 16 + 3) \
    T16((i) * 16 + 4) T16((i) * 16 + 5) T16((i) * 16 + 6) T16((i) * 16 + 7) T16((i) * 16 + 8) \
    T16((i) * 16 + 9) T16((i) * 16 + 10) T16((i) * 16 + 11) T16((i) * 16 + 12) T16((i) * 16 + 13) \
    T16((i) * 16 + 14) T16((i) * 16 + 15)
#define T4096(i) T256((i) * 16 + 0) T256((i) * 16 + 1) T256((i) * 16 + 2) T256((i) * 16 + 3) \
    T256((i) * 16 + 4) T256((i) * 16 + 5) T256((i) * 16 + 6) T256((i) * 16 + 7) T256((i) * 16 + 8) \
    T256((i) * 16 + 9) T256((i) * 16 + 10) T256((i) * 16 + 11) T256((i) * 16 + 12) T256((i) * 16 + 13) \
    T256((i) * 16 + 14) T256((i) * 16 + 15)

enum { WIDE_WORDS = 15 * 4096, NARROW_WORDS = 4 * 256 };

/* What open() leaves in the app's memory. */
typedef struct {
    uint32_t sum, last;
    const uint32_t *end;
} fixture_t;

static inline uint32_t fixture_sum(uint32_t words)
{
    uint32_t sum = 0;
    for (uint32_t i = 0; i < words; ++i)
        sum = sum * 31 + WORD(i);
    return sum;
}
