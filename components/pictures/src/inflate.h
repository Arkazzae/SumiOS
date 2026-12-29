/* Of the PNG decoder only: deflate, RFC 1951, into a ring that the caller empties as it goes. */
#pragma once

#include "internal.h"

typedef struct {
    uint16_t fast[512]; /* Length and symbol by the next 9 bits, 0 for a longer code. */
    uint16_t count[16], symbol[288];
} lengths_t;

typedef struct {
    uint16_t fast[64]; /* The same by 6 bits. */
    uint16_t count[16];
    uint8_t symbol[32];
} distances_t;

typedef struct {
    /* The next byte of the data, -1 at its end. */
    int (*next)(picture_t *p);
    uint8_t *ring;
    uint32_t mask;    /* The size of the ring is a power of 2. */
    uint32_t written; /* Bytes so far. */
    uint32_t bits;
    int32_t left;
    int32_t made_up; /* Zeros of `left` that stand behind the end of the data. */
    uint32_t stored; /* To come in a stored block. */
    uint8_t stage;
    bool last;
    lengths_t lengths;
    distances_t distances;
} inflate_t;

typedef enum { INFLATE_MORE, INFLATE_DONE, INFLATE_DAMAGED } inflate_result_t;

void picture_inflate_start(inflate_t *z);

/* Writes at least `least` bytes unless the data or the work of the step ends, and at most 257 more. */
inflate_result_t picture_inflate(picture_t *p, inflate_t *z, uint32_t least);
