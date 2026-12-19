#pragma once

#include <stddef.h>

#include "sumios/play.h"

/* A single baseline JPEG scan, grey or YCbCr. Supply OS_ALBUM_SIZE squared RGB565
 * pixels in native byte order. Discard the partial result on failure. */
bool album_jpeg(const uint8_t *data, size_t size, uint16_t *pixels);
