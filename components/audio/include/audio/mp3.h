/* MPEG-1, 2 and 2.5 Layer III decoder to one channel: stereo comes out as (L + R) / 2.
 *
 * The caller owns all memory: the decoder, the input and the output. Nothing allocates. The file is
 * read in windows of bytes, in order, from its first byte. docs/audio.md says what is supported. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    MP3_MAX_SAMPLES = 1152, /* In one frame. */
    MP3_MIN_INPUT = 1445,   /* Bytes a call needs, except at the end of the file. */
    MP3_SLOTS = 20,         /* Synthesis blocks: 16 in use, 4 spare. */
};

/* From the Xing or Info frame and the LAME tag at the start of the file. Zero when absent. */
typedef struct {
    uint32_t frames;  /* Frames of audio, without the Info frame. */
    uint32_t bytes;   /* Bytes from the Info frame to the end of the audio. */
    uint16_t delay;   /* Samples the encoder added at the start... */
    uint16_t padding; /* ...and at the end. Both are already left out of what the decoder gives. */
    uint8_t toc[100]; /* Playing time i % starts at toc[i] / 256 of the bytes. Zero when the bit
                         rate is constant. */
} mp3_info_t;

typedef struct {
    /* Of the last frame that gave samples. */
    uint32_t rate;
    uint16_t kbps;

    mp3_info_t info;
    uint32_t audio; /* Where the first frame starts in the file. */

    /* The rest is private. */
    uint32_t pos;       /* Bytes of the file the decoder is past. */
    uint32_t header;    /* Of the last good frame, 0 when not in sync. */
    uint32_t trim;      /* Samples still to leave out at the start. */
    uint32_t left;      /* Samples still to give, UINT32_MAX when unknown. */
    uint16_t info_size; /* Of the Info frame, 0 when there is none. */
    uint16_t stored;    /* Bytes in the reservoir. */
    bool started;       /* The first frame has been seen. */
    uint8_t slot;       /* Newest block of the synthesis buffer. */
    uint8_t scf[2][39];
    uint8_t reservoir[511];
    uint8_t bits[513]; /* Main data of one channel of a granule. */
    int32_t xr[2][576];
    int32_t overlap[576];
    int32_t v[32][MP3_SLOTS];
} mp3_t;

void mp3_init(mp3_t *m);

/* Decodes the next frame. `in` holds `size` bytes of the file from where the decoder is, and `end`
 * says the file ends with them. Sets *used to the bytes the decoder is done with: the caller moves
 * on by that many. It can be more than `size` when a long tag is skipped.
 *
 * Returns the samples written to `pcm`, at most MP3_MAX_SAMPLES. A frame that is broken gives
 * silence. 0 means that a tag, junk or the Info frame was skipped, or that all the samples of the
 * frame were left out as encoder delay or padding. With *used == 0 it means that more input is
 * needed, at least MP3_MIN_INPUT bytes, and when `end` is true, that the file is done. */
int mp3_decode(mp3_t *m, const uint8_t *in, size_t size, bool end, int16_t *pcm, size_t *used);

/* Prepares to play from `sample`, counted from the first one the listener hears, and returns
 * where in the file to read on. Exact to the sample at a constant bit rate. With the seek table of
 * a Xing frame it can land up to a frame early or late. Without one it guesses from the last bit
 * rate. Needs the first frame to have been decoded. */
uint32_t mp3_seek(mp3_t *m, uint32_t sample);

/* File duration in seconds from a decoded header or the last bit rate.
 * Unknown durations and clips shorter than one second return zero. */
uint32_t mp3_duration(const mp3_t *mp3, uint32_t size);
