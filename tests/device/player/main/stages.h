/* The stages of the MP3 decoder, timed apart on the frames of a file in memory.
 *
 * stages.c compiles the decoder's own sources once more, under other names, with a copy of
 * mp3_layer3 that notes the cycle counter between the stages. The decoder of the firmware is left
 * as it is. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    STAGE_SIDE,    /* Side information, and keeping the reservoir. */
    STAGE_SCALES,  /* Copying the bits of a channel together, scale factors. */
    STAGE_HUFFMAN, /* Huffman decoding and requantising, which share one loop. */
    STAGE_STEREO,  /* Middle/side, intensity, and the two channels made one. */
    STAGE_ALIAS,   /* Alias reduction. */
    STAGE_IMDCT,   /* IMDCT with its overlap, and the inversion of odd subbands. */
    STAGE_DCT,     /* The 32-point DCT, and moving the synthesis buffer. */
    STAGE_WINDOW,  /* The window, to 16-bit samples. */
    STAGES,
};

extern const char *const stage_names[STAGES];

typedef struct {
    uint32_t frames;        /* That gave samples. */
    uint64_t whole;         /* Cycles of all of them, from the call to its return. */
    uint64_t spent[STAGES]; /* Of the same frames, by stage. */
} stages_t;

/* Decodes the file with the copy and with mp3_decode, and returns how many frames differ in their
 * samples or in the bytes they used. *frames gets the frames compared. */
int stages_compare(const uint8_t *data, size_t size, uint32_t *frames);

/* Decodes the file `rounds` times with the copy and adds up its cycles. With `huffman_only` the
 * spectrum is decoded but not requantised, so STAGE_HUFFMAN holds Huffman decoding alone and the
 * samples are wrong. */
void stages_time(const uint8_t *data, size_t size, int rounds, bool huffman_only, stages_t *out);
