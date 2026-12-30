#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { WIDTH = 240, HEIGHT = 135, THUMB_W = 40, THUMB_H = 23, JPEG_MAX = 24576 };

typedef struct {
    uint16_t quick[256]; /* bits used, symbol */
    int base[16], limit[16];
    const uint8_t *symbols;
} codes_t;

typedef struct {
    codes_t codes[2][2];
    const uint8_t *q[2], *at, *end;
    unsigned bits, have;
    int previous[3];
    uint8_t blocks[6][64];
} jpeg_t;

/* The baseline 4:2:0 frames from tools/video.py. Destination is the app surface
 * or one 40 x 23 thumbnail. No second framebuffer. */
bool video_jpeg(jpeg_t *j, const uint8_t *data, size_t size, uint16_t *out, bool thumb);
