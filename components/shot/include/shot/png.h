/* A picture of the screen as a PNG file, fed a row at a time.
 *
 * For a device with little memory: one block of deflate with the fixed codes, and repeats of the
 * last three bytes as the only matches. Each row is stored as its difference from the one above,
 * so flat parts of a screen are such repeats. Nothing here allocates or knows the device. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SHOT_WIDTH = 240, SHOT_PIECE = 512 };

/* Takes the next bytes of the file, at most SHOT_PIECE in a call. False when it cannot. */
typedef bool shot_write_t(void *context, const void *data, size_t size);

/* The caller's memory, about 1 KB. */
typedef struct {
    shot_write_t *write;
    void *context;
    uint32_t bits, a, b; /* Bits that wait for a whole byte, and the two sums of Adler-32. */
    uint16_t width, rows, run, used;
    uint8_t count, seen, last[3]; /* Bits waiting, bytes seen up to 3, and those, newest first. */
    bool failed;
    uint16_t above[SHOT_WIDTH];
    uint8_t piece[SHOT_PIECE]; /* An IDAT chunk as it fills. */
} shot_png_t;

/* False for a size it does not take, or when `write` failed. After a failure every call does
 * nothing and says so. */
bool shot_png_begin(shot_png_t *p, int width, int height, shot_write_t *write, void *context);
/* `width` pixels, RGB565 in native byte order. Writes at most two pieces. */
bool shot_png_row(shot_png_t *p, const uint16_t *pixels);
/* True when all rows were there and the whole file has been written. */
bool shot_png_end(shot_png_t *p);
